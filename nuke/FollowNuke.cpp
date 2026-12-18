#include "nuke/FollowNuke.h"
#include "engine/NativeInput.h"
#include "engine/perf/People.h"
#include "framerepair/Memory.h"
#include "framerepair/Rife.h"
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
#include "engine/perf/RifeBinding.h"
#include "store/Internal.h"
#endif
#include "nuke/NativeJob.h"
#include <DDImage/Knob.h>
#include <DDImage/MetaData.h>
#include <DDImage/Read.h>
#include <DDImage/Reader.h>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <thread>

namespace shiftloom::ma::nuke {
namespace fs = std::filesystem;

// Record tag suffix of a sampled backend; the old Ffmpeg/Cuda tags are unchanged.
static const char *backendTagName(perf::RifeBackend b) {
  return b == perf::RifeBackend::Ffmpeg ? "ffmpeg" : b == perf::RifeBackend::Gimm ? "gimm" : b == perf::RifeBackend::Bim ? "bim" : "cuda";
}
static bool backendFromTagName(const std::string &name, perf::RifeBackend &b) {
  if (name == "ffmpeg") b = perf::RifeBackend::Ffmpeg;
  else if (name == "cuda") b = perf::RifeBackend::Cuda;
  else if (name == "gimm") b = perf::RifeBackend::Gimm;
  else if (name == "bim") b = perf::RifeBackend::Bim;
  else return false;
  return true;
}
static bool sampledBackendOk(perf::RifeBackend b) {
  return b == perf::RifeBackend::Ffmpeg || b == perf::RifeBackend::Cuda || b == perf::RifeBackend::Gimm || b == perf::RifeBackend::Bim;
}
using DD::Image::Iop;
using DD::Image::Op;
using DD::Image::Read;
namespace {
void require(bool ok, const char *message) {
  if (!ok)
    throw HostAcquireError(message);
}
bool reformat(Op *op) { return op && !std::strcmp(op->Class(), "Reformat"); }
int endpoint(Op &op, const char *name) {
  auto *k = op.knob(name);
  require(k && !k->isAnimated() && !k->hasExpression(), "Follow requires static movie frame limits.");
  const auto value = k->get<double>(&op.outputContext());
  require(std::isfinite(value) && value >= INT_MIN && value <= INT_MAX && std::floor(value) == value,
          "Follow requires integral movie bounds.");
  return static_cast<int>(value);
}
const char *roleName(int role) { return role ? "Source" : "Target"; }

std::string rangeText(std::int64_t first, std::int64_t last) {
  return std::to_string(first) + ".." + std::to_string(last);
}

std::string returnedContext(const Op &op) {
  const auto &ctx = op.outputContext();
  std::ostringstream message;
  message << "returned frame " << std::setprecision(17) << ctx.frame() << " view " << ctx.view();
  return message.str();
}

void fullScale(Iop &op, std::int64_t frame, int view, bool playbackEdge = false) {
  const auto &ctx = op.outputContext();
  // Nuke can reuse a held Read outside its selected range for the edge frame.
  // movieAt still checks both decoder frame numbers, and verifyLiveBindings
  // requires the saved pixel digest whenever the returned context differs.
  const auto* read = playbackEdge ? dynamic_cast<Read *>(&op) : nullptr;
  const bool held = read && std::isfinite(ctx.frame()) && ctx.frame() == std::floor(ctx.frame()) &&
      ((ctx.frame() > frame && frame == read->expected_last_frame()) ||
       (ctx.frame() < frame && frame == read->expected_first_frame()));
  if ((!held && ctx.frame() != frame) || ctx.view() != view || ctx.scale_x() != 1 || ctx.scale_y() != 1 ||
      ctx.translate_x() || ctx.translate_y()) {
    std::ostringstream message;
    message << "Follow needs the exact input frame and view at full resolution (requested frame " << frame << " view "
            << view << ", " << returnedContext(op) << ", scale " << ctx.scale_x() << " x " << ctx.scale_y()
            << ", translation " << ctx.translate_x() << ", " << ctx.translate_y() << ").";
    throw HostAcquireError(message.str());
  }
  if (op.inErrorState() || op.hasError() || op.aborted())
    throw HostAcquireError("Follow input has an upstream error or abort state (" + returnedContext(op) + ").");
}
} // namespace

Clip snapshotClip(Op &owner, int input) {
  Clip c;
  auto *op = owner.node_input(input, Op::ANY_CONTEXT);
  c.reformatted = reformat(op);
  if (c.reformatted)
    op = op->node_input(0, Op::ANY_CONTEXT);
  auto *read = dynamic_cast<Read *>(op);
  require(read && !std::strcmp(read->Class(), "Read"), "Follow needs a movie Read or a single Reformat over it.");
  c.nodeEdit = read->editVersionHash().value();
  c.display = {endpoint(*read, "first"), endpoint(*read, "last")};
  c.original = {endpoint(*read, "origfirst"), endpoint(*read, "origlast")};
  require(c.display.first >= c.original.first && c.display.last <= c.original.last && c.display.count() > 0 &&
              c.display.count() <= 4096,
          "Follow needs 1 to 4096 frames inside the original movie range.");
  return c;
}

std::uint64_t FollowCapture::budget() const {
  auto ram = fr::availableRam();
  // External MediaPipe process, including interpreter, RGB uploads and inference.
  const auto worker = (512ull << 20) + 32 * pixels;
  require(ram.measured && ram.bytes > worker, "Follow cannot reserve memory for the Face worker.");
  auto cap = std::min<std::uint64_t>(analysisAllowance(2ULL << 30), (ram.bytes - worker) / 4);
  const auto native = (128ull << 20) + 4096 * rows + 4 * pixels + 64 * std::max(geometry[0].width, geometry[1].width);
  require(cap >= native + 65536 * rows + (64ull << 20) + 96 * pixels,
          "Insufficient memory for Follow. Reduce the input range or format.");
  return cap - native;
}

namespace {
Clip movieAt(Iop &image, int role, std::int64_t frame, int view, const Clip *expected) {
  Op *op = &image;
  if (reformat(&image)) {
    require(image.inputs() == 1, "Follow requires a single spatial Reformat.");
    op = image.input(0);
  }
  auto *rd = dynamic_cast<Read *>(op);
  require(rd && (!expected || rd->editVersionHash().value() == expected->nodeEdit), "Follow movie Read changed.");
  rd->validate(true);
  fullScale(*rd, frame, view, !expected && role == 1);
  const auto check = [&](const char *field, std::int64_t actual, std::int64_t required) {
    if (actual == required)
      return;
    std::ostringstream message;
    message << "Follow " << (role ? "Source" : "Target") << " frame " << frame << " view " << view
            << " requires " << field << " = " << required << ", got " << actual << ".";
    throw HostAcquireError(message.str());
  };
  // A validated Read can retain cached metadata after releasing its decoder.
  // Request data preparation once, then require the same live timing evidence.
  if (!rd->getReader()) {
    rd->open();
    fullScale(*rd, frame, view, !expected && role == 1);
  }
  auto *reader = rd->getReader();
  check("Reader available", reader != nullptr, true);
  check("Reader video", reader->videosequence(), true);
  check("Read video", rd->videosequence(), true);
  check("raw", rd->raw(), false);
  check("output type", rd->output_type(), Read::IMAGE);
  check("ignore missing clip", rd->ignore_missing_clip(), false);
  check("frame for Reader", rd->frame_for_reader(), frame);
  check("Reader frame", reader->frame(), frame);
  check("view for Reader", rd->view_for_reader(), view);
  check("current view", rd->current_view(&rd->outputContext()), view);
  const char *file = rd->filename();
  require(file && *file && reader->filename() && !std::strcmp(file, reader->filename()),
          "Follow cannot identify the original movie.");
  const std::string filename(file);
  const auto path = fs::u8path(filename);
  require(path.is_absolute() && fs::is_regular_file(path), "Follow requires a local movie file.");
  const auto bytes = fs::file_size(path);
  const auto modified = fs::last_write_time(path).time_since_epoch().count();
  const auto key = DD::Image::MetaData::FRAME_RATE;
  const auto mediaFps = rd->fetchMetaData(key).getDouble(key);
  require(std::isfinite(mediaFps) && mediaFps > 0, "Follow cannot establish the movie frame rate.");
  const auto rate = hostFpsRational(mediaFps);
  Clip live;
  live.display = {rd->expected_first_frame(), rd->expected_last_frame()};
  if (expected && (live.display.first != expected->display.first || live.display.last != expected->display.last))
    throw HostAcquireError("Read limits " + rangeText(live.display.first, live.display.last) +
                           " differ from selected bounds " + rangeText(expected->display.first, expected->display.last) + ".");
  live.file = filename;
  live.rate = rate;
  live.bytes = bytes;
  live.modified = modified;
  return live;
}
} // namespace

// Called once during real validation, before either the direct or digest path.
// File and metadata I/O must never run for every scanline.
void verifyFollowMovies(const RenderJob &job) {
  const auto &v = *job.view;
  const int count = job.recipe->method == FastMethod::DoubleWarp ? 3 : 2;
  for (int index = 0; index < count; ++index) {
    const int role = index ? 1 : 0;
    auto *image = role ? job.donor[index - 1] : job.target;
    const auto requestedFrame = [&] { return role ? job.recipe->donorFrame[index - 1] : job.outFrame; };
    const auto requested = [&](std::int64_t frame) {
      return std::string("Follow playback ") + roleName(role) + (role ? " donor" : "") + ", requested frame " +
             std::to_string(frame) + " view " + std::to_string(job.outView);
    };
    if (!image)
      throw HostAcquireError(requested(requestedFrame()) + ": no image Op was available for the movie check.");
    image->validate(true);
    const auto frame = requestedFrame();
    try {
      fullScale(*image, frame, job.outView, role == 1);
      const auto first = role ? v.sourceFirst : v.targetFirst;
      const auto last = role ? v.sourceLast : v.targetLast;
      if (image->first_frame() > first || image->last_frame() < last)
        throw HostAcquireError("Observed extent " + rangeText(image->first_frame(), image->last_frame()) +
                               " does not cover saved selected bounds " + rangeText(first, last) + ". Run Analyze again.");
      const auto live = movieAt(*image, role, frame, job.outView, nullptr);
      if (live.display.first != first || live.display.last != last)
        throw HostAcquireError("Read limits " + rangeText(live.display.first, live.display.last) +
                               " differ from saved selected bounds " + rangeText(first, last) + ". Run Analyze again.");
      const auto &saved = v.movies[role];
      require(live.bytes == saved.bytes && live.modified == saved.modified,
              "Movie file identity changed (size or modification time). Run Analyze again.");
      require(live.rate.num == saved.rate.num && live.rate.den == saved.rate.den,
              "Movie media rate changed. Run Analyze again.");
      require(perf::sha256Hex(live.file.data(), live.file.size()) == saved.pathHash,
              "Movie file identity changed (path). Run Analyze again.");
    } catch (const std::exception& e) {
      throw HostAcquireError(requested(frame) + ", " + returnedContext(*image) + ": " + e.what());
    }
  }
}

void FollowCapture::inspect(HostFrameAcquirer &acq) {
  acq.inspectWith([this](Iop &image, int role, std::int64_t frame, int view) {
    require(role == 0 || role == 1, "Invalid Follow role.");
    budget();
    auto &clip = clips[role];
    const auto &g = geometry[role];
    fullScale(image, frame, view);
    const auto &fmt = image.format();
    const auto par = hostFpsRational(fmt.pixel_aspect());
    const HostRange observed{image.first_frame(), image.last_frame()};
    if (observed.first != g.range.first || observed.last != g.range.last)
      throw HostAcquireError("Observed extent " + rangeText(observed.first, observed.last) +
                             " differs from initial evaluated bounds " + rangeText(g.range.first, g.range.last) + ".");
    if (observed.first > clip.display.first || observed.last < clip.display.last)
      throw HostAcquireError("Observed extent " + rangeText(observed.first, observed.last) +
                             " does not cover selected Read bounds " + rangeText(clip.display.first, clip.display.last) + ".");
    if (frame < clip.display.first || frame > clip.display.last)
      throw HostAcquireError("Requested frame is outside selected Read bounds " +
                             rangeText(clip.display.first, clip.display.last) + ".");
    require(!fmt.x() && !fmt.y() && fmt.width() == g.width && fmt.height() == g.height &&
                par.num == g.par.num && par.den == g.par.den &&
                image.x() >= 0 && image.y() >= 0 && image.r() <= g.width && image.t() <= g.height &&
                image.r() > image.x() && image.t() > image.y(),
            "Follow input geometry changed (format, pixel aspect or image bounds).");
    require(image.haveHash(), "Follow input graph identity is unavailable.");
    require(reformat(&image) == clip.reformatted, "Follow input topology changed.");
    const auto live = movieAt(image, role, frame, view, &clip);
    const auto &filename = live.file;
    const auto rate = live.rate;
    const auto bytes = live.bytes;
    const auto modified = live.modified;
    if (clip.file.empty()) {
      clip.file = filename;
      clip.rate = rate;
      clip.bytes = bytes;
      clip.modified = modified;
    }
    require(bytes && clip.file == filename && clip.bytes == bytes && clip.modified == modified &&
                clip.rate.num == rate.num && clip.rate.den == rate.den,
            "The movie file or media rate changed during Follow.");
  });
}

namespace {
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
// The existing Nuke record owns input verification and the single knob switch.
// Keep immutable sampled images beside other results, never in the worker temp folder.
struct SampleOutput final : SampleFiles {
  fs::path staging, output;
  bool created = false, published = false;
  std::vector<fs::path> written;
  explicit SampleOutput(const std::string &base) {
    auto root = fs::u8path(base.empty() ? store::defaultResultsRoot() : base) / "motion-align";
    const auto id = store::detail::newUuid();
    output = root / id;
    staging = root / (".staging-" + id);
  }
  bool reserve(std::uint64_t bytes, std::string &error) override {
    store::detail::createDirectoriesDurable(staging.parent_path());
    if (fs::space(staging.parent_path()).available < bytes) {
      error = "insufficient";
      return false;
    }
    created = fs::create_directory(staging);
    require(created, "Cannot stage interpolation samples.");
    return true;
  }
  bool put(std::uint32_t slot, const std::uint8_t *data, std::size_t n, std::string &) override {
    const auto path = staging / ("slot-" + std::to_string(slot) + ".rgba");
    store::detail::writeFileDurable(path, data, n);
    written.push_back(path);
    return true;
  }
  bool get(std::uint32_t, std::vector<std::uint8_t> &, std::string &error) override {
    error = "interpolation staging is write-only.";
    return false;
  }
  std::string destination() const override { return output.u8string(); }
  void publish() override {
    if (written.empty()) return;
    store::detail::flushDirectory(staging);
    store::detail::renameDurable(staging, output, published);
  }
  ~SampleOutput() override {
    if (published || !created) return;
    std::error_code ec;
    for (const auto &path : written) fs::remove(path, ec);
    fs::remove(staging, ec);
  }
};
#endif

struct Reader final : perf::FrameReader, perf::InputIdentity {
  FollowCapture &capture;
  HostFrameAcquirer &acq;
  FollowInputs inputs;
  int view;
  Rational fps;
  const std::thread::id thread = std::this_thread::get_id();
  const float *pending = nullptr;
  perf::Role pendingRole{};
  std::int64_t pendingFrame = 0;
  Reader(FollowCapture &c, HostFrameAcquirer &a, FollowInputs i, int v, Rational f)
      : capture(c), acq(a), inputs(i), view(v), fps(f) {}
  bool read(perf::Role role, std::int64_t frame, perf::Picture &out, std::string &) override {
    require(thread == std::this_thread::get_id() && !pending, "Invalid Follow read sequence.");
    capture.budget();
    const int slot = role == perf::Role::Source ? 1 : 0;
    const auto &g = capture.geometry[slot];
    const auto &range = capture.clips[slot].display;
    const auto n = static_cast<std::size_t>(g.width * g.height);
    out.width = out.formatWidth = g.width;
    out.height = out.formatHeight = g.height;
    if (role == perf::Role::Mask) {
      require(frame == range.first + static_cast<std::int64_t>(inputs.masks.size()) &&
                  inputs.targetMeta.size() == inputs.masks.size() + 1,
              "Invalid Follow mask read order.");
      std::vector<float> alpha;
      alpha.reserve(n);
      const auto mask = acq.acquireMask(inputs.targetMeta.back(), frame, view, alpha, n, nullptr, true);
      require(mask.hasAlpha && alpha.size() == n, "Follow requires full Target mask coverage.");
      inputs.masks.push_back(mask);
      out.scalarMask = true;
      out.alpha = perf::Alpha::None;
      out.rgba.resize(4 * n);
      for (std::size_t y = 0; y < out.height; ++y)
        for (std::size_t x = 0; x < out.width; ++x)
          out.rgba[4 * ((out.height - 1 - y) * out.width + x)] = alpha[y * out.width + x];
    } else {
      auto &cap = slot ? inputs.source : inputs.target;
      auto &metas = slot ? inputs.sourceMeta : inputs.targetMeta;
      const auto index = static_cast<std::size_t>(frame - range.first);
      const bool reread = slot && index < cap.frames.size();
      require(reread || index == cap.frames.size(), "Invalid movie frame order.");
      HostFrameRequest req;
      req.isTarget = !slot;
      req.opInput = slot;
      req.frame = frame;
      req.view = view;
      req.timing = makeTiming(range, frame, fps);
      out.rgba.assign(4 * n, 0);
      auto picture = acq.acquire(req, [&](std::int64_t y, std::int64_t x, const std::uint8_t *src, std::size_t count) {
        require(y >= 0 && y < g.height && x >= 0 && x <= g.width && count <= static_cast<std::size_t>(g.width - x),
                "Follow row outside format.");
        std::memcpy(out.rgba.data() + 4 * ((g.height - 1 - y) * g.width + x), src, 16 * count);
      });
      out.alpha = picture.meta.channels == "RGBA" ? perf::Alpha::Premultiplied : perf::Alpha::None;
      if (reread) {
        require(picture.digest == cap.frameIdentity.at(index), "interpolation Source changed during sampling.");
      } else {
        cap.add(picture);
        metas.push_back(std::move(picture.meta));
      }
    }
    pending = out.rgba.data();
    pendingRole = role;
    pendingFrame = frame;
    return true;
  }
  bool record(perf::Role role, std::int64_t frame, const perf::Picture &pic, std::string &error) override {
    if (pic.rgba.data() != pending || role != pendingRole || frame != pendingFrame) {
      error = "Follow identity does not match the acquired picture.";
      return false;
    }
    pending = nullptr;
    return true;
  }
  bool verify(perf::Role role, std::int64_t frame, const perf::Picture &picture) override {
    if (role != perf::Role::Source || picture.rgba.data() != pending || role != pendingRole || frame != pendingFrame)
      return false;
    pending = nullptr;
    return true;
  }
};
} // namespace

void solveFollow(FollowCapture &c, HostFrameAcquirer &acq, FollowInputs inputs, int view, Rational fps,
                 const perf::Settings &settings, const std::function<bool()> &cancel,
                 const std::function<void(double)> &progress) {
  perf::Request req;
  req.settings = settings;
  inputs.target.role = "target";
  inputs.source.role = "source";
  for (int role = 0; role < 2; ++role) {
    const auto &g = c.geometry[role];
    require(g.width > 0 && g.height > 0, "Follow format is empty.");
    c.pixels = std::max(c.pixels, static_cast<std::uint64_t>(g.width * g.height));
    c.rows += c.clips[role].display.count();
  }
  c.inspect(acq);
  req.fastBudgetBytes = req.followBudgetBytes = c.budget();
  std::uint64_t done = 0;
  for (int role = 0; role < 2; ++role) {
    auto &t = role ? req.source : req.target;
    const auto &clip = c.clips[role];
    t.start = clip.display.first;
    t.formatWidth = c.geometry[role].width;
    t.formatHeight = c.geometry[role].height;
    t.fps = {fps.num, fps.den};
    t.rows.reserve(clip.display.count());
    for (std::int64_t i = 0; i < clip.display.count(); ++i) {
      if (cancel())
        throw Cancelled{};
      acq.probe(role, t.start + i, view);
      t.rows.push_back(
          {perf::SampleKind::Native, i, {clip.rate.num, clip.rate.den}, static_cast<std::uint64_t>(role + 1), {}});
      progress(0.10 * ++done / c.rows);
    }
  }
  const auto module = loadedModuleDirectory();
  require(!module.empty(), "Cannot locate Follow worker.");
  if (settings.performance.holdAfter) {
    auto h = *settings.performance.holdAfter;
    require(h >= c.clips[0].display.first && h <= c.clips[0].display.last, "Hold frame is outside the Target range.");
  }
  req.face = perf::appFaceProvision(fr::defaultDataDir().u8string(), (fs::u8path(module) / "tools").u8string(),
                                    c.scratch.empty() ? fs::temp_directory_path().u8string() : c.scratch);
  req.pose = perf::appPoseProvision(fr::defaultDataDir().u8string(), (fs::u8path(module) / "tools").u8string(),
                                    c.scratch.empty() ? fs::temp_directory_path().u8string() : c.scratch);
  Reader reader(c, acq, inputs, view, fps);
  perf::Hooks hooks;
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
  std::string destination;
  if (settings.performance.sampling != perf::Sampling::Whole) {
    req.expectedOpenCvDir = module;
    req.sampleFast = !settings.followPerformance;
    req.verifyDirectSource = [&] {
      require(!c.clips[1].reformatted, "Follow interpolation requires a direct Source Read.");
      acq.probe(1, c.clips[1].display.first, view);
    };
    auto files = std::make_unique<SampleOutput>(c.results);
    destination = files->output.u8string();
    c.samples = std::move(files);
    hooks.slots = c.samples.get();
    hooks.rife = perf::makeRifeFactory({}, (fs::u8path(module) / "tools" / "rife_worker.py").u8string());
  }
#endif
  hooks.reader = &reader;
  hooks.identity = &reader;
  std::atomic<bool> stop{false};
  std::atomic<float> fraction{0};
  hooks.cancelled = [&] { return stop.load(); };
  hooks.progress = [&](perf::Stage, float f) { fraction.store(f); };
  hooks.callerCheckpoint = [&] {
    if (cancel())
      stop.store(true);
    progress(0.1 + 0.9 * fraction.load());
  };
  perf::Analysis result;
  perf::Failure failure;
  auto status = perf::analyse(req, hooks, result, failure);
  if (failure.workerExitUnconfirmed)
    throw UnsettledWorker(failure.message);
  if (status == perf::Status::Cancelled || (status == perf::Status::Ok && cancel()))
    throw Cancelled{};
  require(status == perf::Status::Ok, failure.message.c_str());
  require(!reader.pending, "Follow did not finish recording an input.");
  c.budget();
  std::ostringstream header;
  header << (!result.sampled ? std::string("evaluated-clip-v2") :
             std::string("evaluated-") + backendTagName(result.samples.backend) + "-v1");
  for (const auto &clip : c.clips) {
    header << " " << clip.display.first << " " << clip.display.last << " " << clip.rate.num << " " << clip.rate.den
           << " " << perf::sha256Hex(clip.file.data(), clip.file.size()) << " " << clip.bytes << " " << clip.modified;
  }
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
  if (result.sampled) {
    require(destination.find_first_of("\r\n") == std::string::npos, "Invalid interpolation results directory.");
    c.record = header.str() + "\n" + destination + "\n" + perf::serializeAnalysis(result);
    return;
  }
#endif
  c.record = header.str() + "\n" + perf::serializeWholeAnalysis(result);
}

perf::PoseProvision poseProvision(const std::string &scratch) {
  const auto module = loadedModuleDirectory();
  require(!module.empty(), "Cannot locate the pose worker.");
  return perf::appPoseProvision(fr::defaultDataDir().u8string(), (fs::u8path(module) / "tools").u8string(),
                                scratch.empty() ? fs::temp_directory_path().u8string() : scratch);
}

perf::FaceProvision faceProvision(const std::string &scratch) {
  const auto module = loadedModuleDirectory();
  require(!module.empty(), "Cannot locate the face worker.");
  return perf::appFaceProvision(fr::defaultDataDir().u8string(), (fs::u8path(module) / "tools").u8string(),
                                scratch.empty() ? fs::temp_directory_path().u8string() : scratch);
}

#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
std::unique_ptr<SampleFiles> makeSampleFiles(const std::string &results) {
  return std::make_unique<SampleOutput>(results);
}

perf::RifeFactory siblingRifeFactory() {
  const auto module = loadedModuleDirectory();
  require(!module.empty(), "Cannot locate the interpolation worker.");
  return perf::makeRifeFactory({}, (fs::u8path(module) / "tools" / "rife_worker.py").u8string());
}
#endif

void restoreFollow(ViewRecord &v, Rational fps) {
  const auto pos = v.followRecord.find('\n');
  require(pos < 512, "Invalid Follow clip header.");
  std::istringstream input(v.followRecord.substr(0, pos));
  std::string tag;
  input >> tag;
  perf::RifeBackend tagBackend = perf::RifeBackend::Cuda;
  v.sampled = tag.size() > 13 && tag.compare(0, 10, "evaluated-") == 0 && tag.compare(tag.size() - 3, 3, "-v1") == 0 &&
              backendFromTagName(tag.substr(10, tag.size() - 13), tagBackend);
  v.backend = tagBackend;
  v.ffmpeg = v.sampled && tagBackend == perf::RifeBackend::Ffmpeg;
  v.sourceFraming = v.sampled || tag == "evaluated-clip-v2";
  require(v.sourceFraming || tag == "evaluated-clip-v1", "Unsupported Follow clip.");
  perf::Rate rates[2];
  for (int role = 0; role < 2; ++role) {
    std::int64_t first, last, modified;
    std::uint64_t bytes;
    std::string pathHash;
    auto &rate = rates[role];
    require((input >> first >> last >> rate.num >> rate.den >> pathHash >> bytes >> modified) &&
                first == (role ? v.sourceFirst : v.targetFirst) && last == (role ? v.sourceLast : v.targetLast) &&
                rate.num > 0 && rate.den > 0 && bytes && pathHash.size() == 64 &&
                pathHash.find_first_not_of("0123456789abcdef") == std::string::npos,
            "Invalid Follow media identity.");
    v.movies[role] = {std::move(pathHash), bytes, modified, {rate.num, rate.den}};
  }
  require((input >> std::ws).eof(), "Unexpected Follow metadata.");
  perf::Analysis a;
  std::string error;
  fs::path destination;
  if (v.sampled) {
    const auto end = v.followRecord.find('\n', pos + 1);
    require(end != std::string::npos && end - pos <= 8192, "Invalid interpolation results directory.");
    const auto path = v.followRecord.substr(pos + 1, end - pos - 1);
    destination = fs::u8path(path);
    require(destination.is_absolute() && path.find('\0') == std::string::npos, "Invalid interpolation results directory.");
    require(destination.parent_path().filename() == "motion-align", "Invalid interpolation sample location.");
    if (!perf::parseSampledAnalysis(v.followRecord.substr(end + 1), a, error)) throw HostAcquireError(error);
    require(a.sampled && a.samples.backend == v.backend, "Invalid interpolation record.");
  } else if (!perf::parseWholeAnalysis(v.followRecord.substr(pos + 1), a, error))
    throw HostAcquireError(error);
  require(a.targetStart == v.targetFirst && a.targetFps == perf::Rate{fps.num, fps.den} && a.sourceRate == rates[1] &&
              a.donorFrames.front() == v.sourceFirst && a.donorFrames.back() == v.sourceLast &&
              a.recipes.back().targetFrame == v.targetLast && !a.originX && !a.originY &&
              a.targetWidth == v.targetFormat[0] && a.targetHeight == v.targetFormat[1] &&
              a.sourceWidth == v.sourceFormat[0] && a.sourceHeight == v.sourceFormat[1],
          "The Follow result and its input ranges disagree.");
  for (const auto &shot : a.shots) {
    v.result.targetShots.push_back({shot.targetBegin, shot.targetEnd});
    v.result.sourceShots.push_back({shot.sourceBegin, shot.sourceEnd});
  }
  v.performance = a.settings.followPerformance;
  if (v.sampled) {
    require(a.targetStart == v.targetFirst && a.recipes.size() == static_cast<std::size_t>(v.targetLast - v.targetFirst + 1),
            "Incomplete interpolation target range.");
    require(a.donorFrames.size() == static_cast<std::size_t>(v.sourceLast - v.sourceFirst + 1),
            "Incomplete interpolation donor range.");
    std::size_t shot = 0;
    for (std::size_t i = 0; i < a.recipes.size(); ++i) {
      while (i >= a.shots.at(shot).targetEnd) ++shot;
      auto row = a.samples.rows.at(i);
      if (row.op == perf::SampleOpKind::Hold) {
        row = a.samples.rows.at(row.index);
        ++v.heldCount;
      }
      FastRecipe r;
      r.targetFrame = a.recipes[i].targetFrame;
      r.targetIndex = static_cast<std::uint32_t>(i);
      r.sourceShot = r.targetShot = static_cast<std::uint32_t>(shot);
      r.flagged = a.recipes[i].flagged;
      if (row.op == perf::SampleOpKind::Between) {
        const auto &slot = a.samples.slots.at(row.index);
        require(slot.width == a.sourceWidth && slot.height == a.sourceHeight && !slot.originX && !slot.originY,
                "Invalid interpolation slot geometry.");
        r.method = FastMethod::DoubleWarp; // request both donors for live identity checks
        r.donorIndex[0] = slot.lo;
        double fraction;
        std::memcpy(&fraction, &slot.fractionBits, sizeof fraction);
        r.blendWeight = 1.0 - fraction;
        r.donorIndex[1] = slot.hi;
        const auto file = destination / ("slot-" + std::to_string(row.index) + ".rgba");
        v.samples.emplace(r.targetFrame, ViewRecord::SampleFile{file.u8string(), slot.payloadSha256});
      } else {
        require(row.op == perf::SampleOpKind::Direct, "Invalid interpolation row.");
        r.donorIndex[0] = r.donorIndex[1] = row.index;
      }
      for (int k = 0; k < 2; ++k) r.donorFrame[k] = a.donorFrames.at(r.donorIndex[k]);
      r.displayDonor = r.donorIndex[0];
      v.result.recipes.push_back(r);
      if (v.performance) v.unresolved += a.decisions.at(i).status == perf::RowStatus::Unresolved;
    }
    return;
  }
  for (std::size_t i = 0; i < a.decisions.size(); ++i) {
    const auto &d = a.decisions[i];
    FastRecipe r;
    r.targetIndex = static_cast<std::uint32_t>(i);
    r.targetFrame = d.graph;
    r.targetShot = r.sourceShot = d.shot;
    r.donorIndex[0] = r.donorIndex[1] = r.displayDonor = d.donor;
    r.donorFrame[0] = r.donorFrame[1] = a.donorFrames[d.donor];
    r.flagged = a.recipes[i].flagged;
    v.result.recipes.push_back(r);
    v.unresolved += d.status == perf::RowStatus::Unresolved;
    v.heldCount += d.hold;
  }
}

// ---- evaluated-input (E) records (plan R4 C3, corrections D4) --------------------------------------------------------------
// Header `evaluated-fast-v1 <tFirst> <tLast> <sFirst> <sLast> <tRate> <sRate>` (rates written num/den), or the ffmpeg / cuda tag for
// a sampled record followed by a destination line, then the v2 analysis. No movie identity: the proofs are the ViewRecord hashes
// and digests.
bool isEvaluatedFastRecord(const std::string &r) { return r.compare(0, 15, "evaluated-fast-") == 0; }

std::string evaluatedFastRecord(const ViewRecord &v, const perf::Analysis &a, const std::string &destination) {
  require((a.recordVersion == 2 || a.recordVersion == 3) && !a.settings.followPerformance, "Invalid evaluated-input result.");
  require(a.sampled == !destination.empty(), "Invalid interpolation results directory.");
  require(!a.sampled || sampledBackendOk(a.samples.backend),
          "Invalid interpolation record.");
  std::ostringstream header;
  header << (!a.sampled ? std::string("evaluated-fast-v1") : std::string("evaluated-fast-") + backendTagName(a.samples.backend) + "-v1")
         << ' ' << v.targetFirst << ' ' << v.targetLast << ' ' << v.sourceFirst << ' ' << v.sourceLast << ' '
         << a.targetFps.num << '/' << a.targetFps.den << ' ' << a.sourceRate.num << '/' << a.sourceRate.den;
  require(header.str().size() < 512, "Invalid evaluated record header.");
  std::string text = header.str() + "\n";
  if (a.sampled) {
    require(destination.size() <= 8192 && destination.find_first_of("\r\n") == std::string::npos,
            "Invalid interpolation results directory.");
    text += destination + "\n";
  }
  return text + perf::serializeAnalysis(a);
}

namespace {
bool parseRate(const std::string &text, perf::Rate &rate) {
  const auto slash = text.find('/');
  if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size() ||
      text.find_first_not_of("0123456789/") != std::string::npos || text.find('/', slash + 1) != std::string::npos ||
      slash > 18 || text.size() - slash - 1 > 18)
    return false;
  rate.num = std::stoll(text.substr(0, slash));
  rate.den = std::stoll(text.substr(slash + 1));
  return rate.num > 0 && rate.den > 0;
}
}

void restoreFast(ViewRecord &v, Rational fps) {
  v.keyList = false;
  v.keyTimes.clear();
  v.kept = v.filled = 0;
  v.filledRows.clear();
  const auto pos = v.followRecord.find('\n');
  require(pos < 512, "Invalid evaluated record header.");
  std::istringstream input(v.followRecord.substr(0, pos));
  std::string tag;
  input >> tag;
  perf::RifeBackend tagBackend = perf::RifeBackend::Cuda;
  const bool sampled = tag.size() > 18 && tag.compare(0, 15, "evaluated-fast-") == 0 && tag.compare(tag.size() - 3, 3, "-v1") == 0 &&
                       backendFromTagName(tag.substr(15, tag.size() - 18), tagBackend);
  const bool ffmpeg = sampled && tagBackend == perf::RifeBackend::Ffmpeg;
  require(sampled || tag == "evaluated-fast-v1", "Unsupported evaluated record.");
  std::int64_t tFirst, tLast, sFirst, sLast;
  std::string tText, sText;
  perf::Rate tRate, sRate;
  require((input >> tFirst >> tLast >> sFirst >> sLast >> tText >> sText) && tFirst == v.targetFirst && tLast == v.targetLast &&
              sFirst == v.sourceFirst && sLast == v.sourceLast && parseRate(tText, tRate) && parseRate(sText, sRate) &&
              (input >> std::ws).eof(),
          "Invalid evaluated record header.");
  perf::Analysis a;
  std::string error;
  fs::path destination;
  std::size_t payload = pos + 1;
  if (sampled) {
    const auto end = v.followRecord.find('\n', pos + 1);
    require(end != std::string::npos && end - pos <= 8192, "Invalid interpolation results directory.");
    const auto path = v.followRecord.substr(pos + 1, end - pos - 1);
    destination = fs::u8path(path);
    require(destination.is_absolute() && path.find('\0') == std::string::npos, "Invalid interpolation results directory.");
    require(destination.parent_path().filename() == "motion-align", "Invalid interpolation sample location.");
    payload = end + 1;
  }
  if (!perf::parseFastAnalysis(v.followRecord.substr(payload), a, error)) throw HostAcquireError(error);
  require((a.recordVersion == 2 || a.recordVersion == 3) && !a.settings.followPerformance && a.sampled == sampled &&
              (!sampled || a.samples.backend == tagBackend),
          "Invalid evaluated record.");
  require(!a.donorFrames.empty() && !a.recipes.empty(), "The evaluated result and its input ranges disagree.");
  require(a.targetStart == v.targetFirst && a.targetFps == perf::Rate{fps.num, fps.den} && a.targetFps == tRate &&
              a.sourceRate == sRate && a.donorFrames.front() == v.sourceFirst && a.donorFrames.back() == v.sourceLast &&
              a.recipes.back().targetFrame == v.targetLast && !a.originX && !a.originY &&
              a.targetWidth == v.targetFormat[0] && a.targetHeight == v.targetFormat[1] &&
              a.sourceWidth == v.sourceFormat[0] && a.sourceHeight == v.sourceFormat[1],
          "The evaluated result and its input ranges disagree.");
  require(a.recipes.size() == static_cast<std::size_t>(v.targetLast - v.targetFirst + 1) &&
              a.donorFrames.size() == static_cast<std::size_t>(v.sourceLast - v.sourceFirst + 1),
          "Incomplete evaluated target or donor range.");
  std::vector<perf::Shot> shots = a.shots;
  if (shots.empty())
    shots.push_back({0, static_cast<std::uint32_t>(a.recipes.size()), 0, static_cast<std::uint32_t>(a.donorFrames.size())});
  v.result = {};
  for (const auto &shot : shots) {
    v.result.targetShots.push_back({shot.targetBegin, shot.targetEnd});
    v.result.sourceShots.push_back({shot.sourceBegin, shot.sourceEnd});
  }
  v.samples.clear();
  v.heldCount = v.unresolved = 0;
  v.performance = false;
  std::size_t shot = 0;
  for (std::size_t i = 0; i < a.recipes.size(); ++i) {
    while (i >= shots.at(shot).targetEnd) ++shot;
    require(a.recipes[i].targetFrame == v.targetFirst + static_cast<std::int64_t>(i), "Invalid evaluated recipe.");
    FastRecipe r;
    r.targetFrame = a.recipes[i].targetFrame;
    r.targetIndex = static_cast<std::uint32_t>(i);
    r.sourceShot = r.targetShot = static_cast<std::uint32_t>(shot);
    r.flagged = a.recipes[i].flagged;
    if (sampled) {
      const auto &row = a.samples.rows.at(i);
      if (row.op == perf::SampleOpKind::Between) {
        const auto &slot = a.samples.slots.at(row.index);
        require(slot.width == a.sourceWidth && slot.height == a.sourceHeight && !slot.originX && !slot.originY,
                "Invalid interpolation slot geometry.");
        r.method = FastMethod::DoubleWarp; // request both donors for live identity checks
        r.donorIndex[0] = slot.lo;
        double fraction;
        std::memcpy(&fraction, &slot.fractionBits, sizeof fraction);
        r.blendWeight = 1.0 - fraction;
        r.donorIndex[1] = slot.hi;
        const auto file = destination / ("slot-" + std::to_string(row.index) + ".rgba");
        v.samples.emplace(r.targetFrame, ViewRecord::SampleFile{file.u8string(), slot.payloadSha256});
      } else {
        require(row.op == perf::SampleOpKind::Direct, "Invalid interpolation row."); // Fast never holds
        r.donorIndex[0] = r.donorIndex[1] = row.index;
      }
    } else {
      require(a.recipes[i].method == 0, "Invalid evaluated recipe.");
      r.donorIndex[0] = r.donorIndex[1] = a.recipes[i].donorIndex[0];
    }
    for (int k = 0; k < 2; ++k) r.donorFrame[k] = a.donorFrames.at(r.donorIndex[k]);
    r.displayDonor = r.donorIndex[0];
    v.result.recipes.push_back(r);
  }
  // v3 retime keys, derived on load: each keyed row's AI time (a donor-table position) interpolated to an absolute Source frame.
  if (a.recordVersion == 3) {
    v.keyList = true;
    v.kept = a.kept;
    v.filled = a.filled;
    for (std::size_t i = 0; i < a.recipes.size(); ++i) {
      const auto &r = a.recipes[i];
      if (r.tier == static_cast<std::uint8_t>(FastTimingTier::Interpolated)) v.filledRows.insert(r.targetFrame);
      if (!r.keyed) continue;
      const double p = r.keyTime;
      require(std::isfinite(p) && p >= 0.0 && p <= static_cast<double>(a.donorFrames.size() - 1), "Invalid retime key.");
      const auto lo = static_cast<std::size_t>(std::floor(p));
      const double f = p - static_cast<double>(lo);
      double value = static_cast<double>(a.donorFrames[lo]);
      if (f != 0.0) {
        require(lo + 1 < a.donorFrames.size(), "Invalid retime key.");
        value = static_cast<double>(a.donorFrames[lo]) + f * static_cast<double>(a.donorFrames[lo + 1] - a.donorFrames[lo]);
      }
      v.keyTimes[r.targetFrame] = value;
    }
    require(!v.keyTimes.empty(), "The retime record has no keys.");
  }
  v.sampled = sampled;
  v.ffmpeg = ffmpeg;
  v.backend = tagBackend;
  v.sourceFraming = true; // the native evaluated Source raster is delivered
  v.evaluated = true;
}

bool savedFastAnalysis(const ViewRecord &v, perf::Analysis &a) {
  if (!v.evaluated) return false;
  auto start = v.followRecord.find('\n');
  if (start == std::string::npos) return false;
  if (v.sampled) start = v.followRecord.find('\n', start + 1);
  if (start == std::string::npos) return false;
  std::string error;
  return perf::parseFastAnalysis(v.followRecord.substr(start + 1), a, error);
}
} // namespace shiftloom::ma::nuke
