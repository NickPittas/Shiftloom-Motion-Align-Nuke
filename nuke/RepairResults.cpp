#include "nuke/RepairResults.h"
#include "engine/NativeInput.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#endif

namespace shiftloom::ma::nuke {
namespace {
namespace fs = std::filesystem;
void require(bool ok, const char *why) {
  if (!ok)
    throw HostAcquireError(why);
}
fs::path modulePath() {
#ifdef _WIN32
  HMODULE handle{};
  require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(&modulePath), &handle) != 0,
          "Cannot locate the repair module.");
  std::wstring name(32768, 0);
  auto size = GetModuleFileNameW(handle, name.data(), static_cast<DWORD>(name.size()));
  require(size && size < name.size(), "Cannot resolve the repair module.");
  name.resize(size);
  return fs::path(name).parent_path();
#else
  return fs::u8path(loadedModuleDirectory());
#endif
}

struct Staging final : fr::Sink {
  RepairSource &source;
  store::PublishJob publication;
  store::Snapshot snapshot;
  std::vector<bool> expected;
  const std::int64_t first;
  Staging(RepairSource &src, const std::string &root, const fr::Requests &requests)
      : source(src), publication(store::Kind::FrameRepair, root), expected(src.count()), first(src.time().first) {
    for (auto i : requests.ordinals)
      expected.at(i) = true;
    snapshot.edits.frames = requests.normalised;
    snapshot.outputs.reserve(requests.ordinals.size());
  }
  store::InputKey key(size_t i) const {
    const auto &ev = source.evidence(i);
    require(ev.local.haveHash && ev.meta.frame == first + static_cast<int64_t>(i) &&
                ev.meta.view == source.evidence(0).meta.view,
            "Missing or inconsistent repair input.");
    return {store::Role::Source, ev.meta.frame, ev.meta.view};
  }
  store::OutputRecord &add(size_t i, store::OutputState state) {
    require(expected.at(i), "Unexpected or repeated repair result.");
    expected[i] = false;
    auto &row = snapshot.outputs.emplace_back();
    auto own = key(i);
    row.frame = own.frame;
    row.view = own.view;
    row.state = state;
    return row;
  }
  void stage(const fr::SolvedFrame &r, fr::Job &job) override {
    if (job.cancelled())
      throw Cancelled{};
    require(r.donorA < r.ordinal && r.ordinal < r.donorB && r.donorB < expected.size(), "Invalid repair bracket.");
    auto &row = add(r.ordinal, store::OutputState::Resolved);
    row.required = {key(r.ordinal), key(r.donorA), key(r.donorB)};
    row.files = {"repair-" + std::to_string(r.ordinal) + ".rgba"};
    auto &im = r.image;
    const auto &m = source.evidence(r.ordinal).meta;
    require(im.width == m.format[2] && im.height == m.format[3] && im.data.size() == size_t(im.width) * im.height &&
                r.blend >= 0 && r.blend <= 1,
            "Invalid repair image.");
    const auto size = 12 + 16 * im.data.size();
    std::uintmax_t available = 0;
    require(publication.availablePayloadBytes(available) && available >= size, "Insufficient space for repairs.");
    std::vector<uint8_t> bytes(size);
    std::memcpy(bytes.data(), &im.width, 4);
    std::memcpy(bytes.data() + 4, &im.height, 4);
    std::memcpy(bytes.data() + 8, &r.blend, 4);
    std::memcpy(bytes.data() + 12, im.data.data(), size - 12);
    publication.addPayload(row.files.front(), bytes.data(), size);
  }
  // The unpublished PublishJob owns all staged files until this scope unwinds.
  void discard() noexcept override { snapshot.outputs.clear(); }
};
} // namespace
std::filesystem::path retimeWorker() { return modulePath() / "tools" / "rife_worker.py"; }

std::string generateRepairs(RepairSource &source, const fr::Requests &requests, fr::Engine engine, bool protect,
                            const std::string &folder, const std::string &color, fr::Job &job, std::string &message) {
  require(!requests.ordinals.empty(), "Add at least one frame inside Source before Generate.");
  auto &budget = source.budget();
  budget.retain(128ull << 20);
  const auto root = folder.empty() ? store::defaultResultsRoot() : folder;
  require(root.size() <= 4096 && fs::u8path(root).is_absolute(), "Choose an absolute results folder.");
  require(requests.normalised.size() <= 65536 &&
              2 * ((128u << 10) + 128 * source.count() + 512 * requests.ordinals.size()) + 128 <= (8u << 20),
          "Repair record exceeds 8 MiB.");
  fr::GenerateOptions options;
  options.engine = engine;
  options.protectCuts = protect;
  options.firstNumber = source.time().first;
  if (engine != fr::Engine::Ffmpeg) {
    auto path = modulePath();
    require(path.is_absolute(), "Cannot resolve RIFE tools.");
    options.rife.workerScript = path / "tools" / "rife_worker.py";
    options.rife.dataDir = fr::defaultDataDir();
  }
  Staging sink(source, root, requests);
  auto summary = fr::generate(source, requests, options, sink, job, budget);
  message = summary.status;
  if (!summary.publish || summary.repaired.empty())
    return {};
  require(sink.snapshot.outputs.size() == summary.repaired.size(), "Missing staged repair.");
  for (const auto &span : summary.blocked) {
    require(span.first <= span.last && span.last < source.count(), "Invalid unresolved span.");
    for (auto i = span.first; i <= span.last; ++i)
      sink.add(i, store::OutputState::Unresolved);
  }
  require(std::none_of(sink.expected.begin(), sink.expected.end(), [](bool x) { return x; }),
          "Incomplete repair coverage.");
  const auto &m = source.evidence(0).meta;
  sink.snapshot.settings = {{"schema", "nuke-repair-1"},
                            {"engine", fr::engineLabel(engine)},
                            {"protectCuts", protect ? "1" : "0"},
                            {"first", std::to_string(m.rangeFirst)},
                            {"last", std::to_string(m.rangeLast)},
                            {"fps", std::to_string(m.fps.num) + "/" + std::to_string(m.fps.den)},
                            {"color", color},
                            {"width", std::to_string(m.format[2])},
                            {"height", std::to_string(m.format[3])},
                            {"view", m.view}};
  for (size_t i = 0; i < source.count(); ++i)
    sink.publication.recordInputDigest(sink.key(i), source.evidence(i).digest);
  store::PublishCallbacks cb;
  std::string text;
  size_t verified = 0;
  cb.cancelled = [&] { return job.cancelled(); };
  cb.settings = [&] { return sink.snapshot.settings; };
  cb.edits = [&] { return sink.snapshot.edits; };
  cb.reader = [&](const store::InputKey &key, store::FrameConsumer &consume) {
    const auto i = static_cast<size_t>(key.frame - options.firstNumber);
    require(sink.key(i) == key, "Unknown repair verification input.");
    auto frame = source.read(i, [&](uint32_t w, uint32_t h, uint64_t bytes) { budget.publish(w, h, bytes); });
    consume.image(source.evidence(i).meta);
    auto &im = frame.image;
    for (size_t y = im.height; y > 0; --y)
      consume.pixels(reinterpret_cast<const uint8_t *>(im.data.data() + (y - 1) * im.width), im.width);
    job.progress("verifying", ++verified, source.count());
  };
  cb.switchManifest = [&](const std::string &value) {
    if (job.cancelled() || verified != source.count() || value.size() > (8u << 20))
      return false;
    text = value;
    return true;
  };
  sink.publication.publish(sink.snapshot, cb);
  return text;
}
} // namespace shiftloom::ma::nuke

#include <climits>
#include <mutex>
#include <set>
namespace shiftloom::ma::nuke {
std::shared_ptr<const SavedRepairs> savedRepairs(const std::string &text) {
  require(!text.empty() && text.size() <= (8u << 20), "Invalid repair record size.");
  static std::mutex mutex;
  static std::weak_ptr<const SavedRepairs> last;
  {
    std::lock_guard<std::mutex> lock(mutex);
    auto hit = last.lock();
    if (hit && hit->text == text)
      return hit;
  }
  PixelReservation temporary;
  temporary.reserve((8ull << 20) + 2 * text.size());
  auto s = std::make_shared<SavedRepairs>();
  s->reservation.reserve((8ull << 20) + 3 * text.size());
  s->text = text;
  s->manifest = store::parseRepairManifest(text);
  auto &m = s->manifest;
  require(m.kind == store::Kind::FrameRepair && !m.inputs.empty() && !m.files.empty() && !m.snapshot.maskConnected,
          "Incomplete repair record.");
  auto &view = m.inputs.front().key.view;
  std::set<int64_t> inputs;
  for (auto &in : m.inputs)
    require(in.key.role == store::Role::Source && in.key.view == view && in.key.frame >= INT_MIN &&
                in.key.frame <= INT_MAX && inputs.insert(in.key.frame).second,
            "Invalid repair inputs.");
  const int64_t first = *inputs.begin();
  require(*inputs.rbegin() - first + 1 == static_cast<int64_t>(inputs.size()), "Incomplete Source range.");
  std::set<std::string> files;
  for (auto &f : m.files)
    require(files.insert(f.name).second, "Duplicate saved repair.");
  auto requests = fr::parseFrames(m.snapshot.edits.frames, first, inputs.size(), 4096);
  std::set<size_t> expected(requests.ordinals.begin(), requests.ordinals.end());
  for (auto &o : m.snapshot.outputs) {
    require(o.view == view && inputs.count(o.frame) && expected.erase(static_cast<size_t>(o.frame - first)),
            "Repair request mismatch.");
    if (o.state == store::OutputState::Resolved) {
      require(o.required.size() == 3 && o.required[0].frame == o.frame && o.required[1].frame < o.frame &&
                  o.required[2].frame > o.frame && o.files.size() == 1 && files.erase(o.files.front()),
              "Invalid saved repair donors.");
    } else
      require(o.required.empty() && o.files.empty(), "Invalid unresolved repair.");
  }
  require(expected.empty() && files.empty(), "Incomplete saved repairs.");
  std::lock_guard<std::mutex> lock(mutex);
  last = s;
  return s;
}

const store::OutputRecord *SavedRepairs::lookup(double frame, int view) const {
  require(std::isfinite(frame) && frame >= INT_MIN && frame <= INT_MAX && std::floor(frame) == frame,
          "Use whole frames for saved repairs.");
  auto name = DD::Image::OutputContext::viewname(view);
  require(name == manifest.inputs.front().key.view, "Saved repairs belong to another view.");
  auto *o = manifest.find(static_cast<int64_t>(frame), name);
  return o && o->state == store::OutputState::Resolved ? o : nullptr;
}

fr::Image repairedImage(PixelReservation &pixels, const SavedRepairs &saved, const store::OutputRecord &row,
                        DD::Image::Iop *inputs[3], Rational fps, const std::function<bool()> &cancel) {
  int w = inputs[0]->format().width(), h = inputs[0]->format().height();
  require(w > 0 && h > 0 && uint64_t(w) * h <= 16777216, "Unsupported repair dimensions.");
  const auto p = uint64_t(w) * h;
  pixels.reserve(96 * p + 64ull * w + (16ull << 20));
  auto &m = saved.manifest;
  auto file = std::find_if(m.files.begin(), m.files.end(), [&](const auto &f) { return f.name == row.files.front(); });
  require(file != m.files.end() && file->size == 12 + 16 * p, "Saved repair geometry changed.");
  fr::Frame own;
  size_t offset = 0;
  auto result = store::verifyForRender(
      m, row.frame, row.view, false, [&](const store::InputKey &key, store::FrameConsumer &consume) {
        require(offset < 3 && key == row.required[offset], "Unexpected repair input.");
        std::vector<float> rgba;
        auto meta = repairInput(*inputs[offset], key.frame, fps, w, h, rgba, cancel, true);
        consume.image(meta);
        consume.pixels(reinterpret_cast<const uint8_t *>(rgba.data()), p);
        if (!offset) {
          own.alpha = meta.channels == "RGBA" ? fr::AlphaState::Premultiplied : fr::AlphaState::None;
          own.image = fr::Image(w, h);
          own.placement = {own.image.width, own.image.height, 0, 0};
          for (int y = 0; y < h; ++y)
            std::memcpy(own.image.data.data() + size_t(h - 1 - y) * w, rgba.data() + size_t(y) * w * 4, size_t(w) * 16);
        }
        ++offset;
      });
  require(offset == 3 && result.files.size() == 1 && result.files[0].size() == file->size, "Missing repair payload.");
  auto data = result.files[0].data();
  uint32_t width, height;
  float blend;
  std::memcpy(&width, data, 4);
  std::memcpy(&height, data + 4, 4);
  std::memcpy(&blend, data + 8, 4);
  require(width == own.image.width && height == own.image.height && blend >= 0 && blend <= 1,
          "Invalid saved repair header.");
  fr::Image solved(width, height);
  std::memcpy(solved.data.data(), data + 12, 16 * p);
  for (auto &v : solved.data)
    require(std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && v[3] == 1, "Invalid saved pixel.");
  if (cancel())
    throw Cancelled{};
  return fr::restoreAlpha(own, solved, blend);
}
} // namespace shiftloom::ma::nuke
