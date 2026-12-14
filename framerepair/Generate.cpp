// Generate (app src/comp/frame_repair{.rs,/job.rs}): cut-only analysis plus the
// explicit request set, contiguous groups, donors, one engine, staged results.
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "framerepair/Ffmpeg.h"
#include "framerepair/FrameRepair.h"
#include "framerepair/Internal.h"

namespace shiftloom::fr {
namespace {

struct Group {
  std::size_t first = 0;  // inclusive requested ordinals
  std::size_t last = 0;
};

struct Donors {
  std::size_t a = 0;
  std::size_t b = 0;
  Frame frameA;
  Frame frameB;
};

bool sameShape(const Frame& x, const Frame& y) {
  return x.image.width == y.image.width && x.image.height == y.image.height && x.placement == y.placement;
}

// The app's anchor equality: stored RGBA with float equality.
bool samePixels(const Frame& x, const Frame& y) { return x.image.data == y.image.data; }

// First cut c with after < c <= upTo.
std::optional<std::size_t> cutIn(const std::vector<std::size_t>& cuts, std::size_t after, std::size_t upTo) {
  for (std::size_t c : cuts)
    if (c > after && c <= upTo) return c;
  return std::nullopt;
}

// Identical initial donors: the nearest distinct eligible frame on either side
// (shortest span, the left one on a tie), opposite the original donor. The cut
// guard, the range and the requested set bound the search.
bool widenDonors(Source& source, Job& job, const Group& g, const std::vector<std::size_t>& cuts,
                 const std::set<std::size_t>& requested, Donors& donors) {
  const Frame identical = donors.frameA;
  const std::size_t count = source.count();
  std::size_t shotFirst = 0, shotEnd = count;
  for (std::size_t c : cuts) {
    if (c <= g.first) shotFirst = std::max(shotFirst, c);
    if (c > g.last) shotEnd = std::min(shotEnd, c);
  }
  bool leftOpen = true, rightOpen = true;
  for (std::size_t distance = 1; leftOpen || rightOpen; ++distance) {
    for (const bool left : {true, false}) {
      bool& open = left ? leftOpen : rightOpen;
      if (!open) continue;
      if (left ? distance > g.first || g.first - distance < shotFirst : g.last + distance >= shotEnd) {
        open = false;
        continue;
      }
      const std::size_t k = left ? g.first - distance : g.last + distance;
      if (left ? k >= donors.a : k <= donors.b) continue;  // the original donor itself
      if (requested.count(k) != 0) continue;
      detail::checkCancelled(job);
      Frame candidate;
      try {
        candidate = detail::readFrame(source, k);
      } catch (const Error& e) {
        // Cancellation, engine and sink failures stay job-fatal; an unreadable
        // candidate is simply not an eligible donor and the search continues.
        if (e.kind() != ErrorKind::Input) throw;
        continue;
      } catch (const std::exception&) {
        continue;
      }
      if (!sameShape(candidate, identical)) {
        open = false;
        continue;
      }
      if (samePixels(candidate, identical)) continue;
      if (left) {
        donors.a = k;
        donors.frameA = std::move(candidate);
      } else {
        donors.b = k;
        donors.frameB = std::move(candidate);
      }
      return true;
    }
  }
  return false;
}

// Straight linear RGB, alpha 1; associated colour is divided by a finite
// positive alpha, otherwise black.
Image straightRgb(const Frame& frame) {
  Image out(frame.image.width, frame.image.height);
  for (std::size_t i = 0; i < out.data.size(); ++i) {
    const auto& p = frame.image.data[i];
    if (frame.alpha != AlphaState::Premultiplied)
      out.data[i] = {p[0], p[1], p[2], 1.0f};
    else if (std::isfinite(p[3]) && p[3] > 0.0f)
      out.data[i] = {p[0] / p[3], p[1] / p[3], p[2] / p[3], 1.0f};
    else
      out.data[i] = {0.0f, 0.0f, 0.0f, 1.0f};
  }
  return out;
}

std::string frameList(const Summary& summary, std::int64_t firstNumber) {
  std::vector<FrameSpan> spans = summary.outOfRange;
  for (const NotRepairable& n : summary.blocked)
    spans.push_back({firstNumber + static_cast<std::int64_t>(n.first), firstNumber + static_cast<std::int64_t>(n.last)});
  std::sort(spans.begin(), spans.end(), [](const FrameSpan& a, const FrameSpan& b) { return a.first < b.first; });
  std::string out;
  for (const FrameSpan& s : spans) {
    if (!out.empty()) out += ", ";
    out += std::to_string(s.first);
    if (s.last != s.first) out += "-" + std::to_string(s.last);
  }
  return out;
}

void finish(Summary& summary, std::int64_t firstNumber) {
  summary.publish = !summary.repaired.empty();
  if (summary.publish) {
    const std::size_t n = summary.repaired.size();
    summary.status = std::to_string(n) + (n == 1 ? " frame repaired (" : " frames repaired (") +
                     engineLabel(summary.engine) + ")";
  } else {
    summary.status = "Nothing generated";
  }
  const std::string list = frameList(summary, firstNumber);
  if (!list.empty()) summary.status += ". Not repairable: " + list;
}

Summary run(Source& source, const Requests& requests, const GenerateOptions& options, Sink& sink, Job& job) {
  Summary summary;
  summary.engine = options.engine;
  summary.outOfRange = requests.outOfRange;
  const std::size_t count = source.count();
  std::set<std::size_t> requested(requests.ordinals.begin(), requests.ordinals.end());
  if (!requested.empty() && *requested.rbegin() >= count)
    throw Error(ErrorKind::Input, "a requested frame is outside the usable range");
  if (requested.empty()) {
    finish(summary, options.firstNumber);
    return summary;
  }

  AnalyseOptions analyseOptions;
  analyseOptions.analysisWidth = options.analysisWidth;
  if (options.protectCuts) summary.cuts = analyse(source, job, analyseOptions).cuts;

  auto number = [&](std::size_t ordinal) {
    return std::to_string(options.firstNumber + static_cast<std::int64_t>(ordinal));
  };

  // Contiguous groups with their structural refusals.
  std::vector<Group> groups;
  for (auto it = requested.begin(); it != requested.end();) {
    Group g{*it, *it};
    for (++it; it != requested.end() && *it == g.last + 1; ++it) g.last = *it;
    if (g.first == 0) {
      summary.blocked.push_back({g.first, g.last, "no retained frame precedes the group"});
    } else if (g.last + 1 >= count) {
      summary.blocked.push_back({g.first, g.last, "no frame follows the group"});
    } else if (const auto cut = cutIn(summary.cuts, g.first - 1, g.last + 1)) {
      summary.blocked.push_back({g.first, g.last, "a cut at frame " + number(*cut) + " falls inside the bracket"});
    } else {
      groups.push_back(g);
    }
  }
  if (groups.empty()) {
    finish(summary, options.firstNumber);
    return summary;
  }

  // The engine, resolved before any donor is read.
  std::unique_ptr<RifeSession> session;
  const CancelFn cancel = [&job] { return job.cancelled(); };
  if (options.engine == Engine::Ffmpeg)
    ffmpeg::ready(cancel);
  else
    session = RifeSession::open(options.rife, options.engine == Engine::RifeCpu ? Backend::Cpu : Backend::Cuda, cancel);

  std::size_t total = 0, done = 0;
  for (const Group& g : groups) total += g.last - g.first + 1;
  job.progress("interpolating", 0, total);

  for (const Group& g : groups) {
    detail::checkCancelled(job);
    Donors donors;
    donors.a = g.first - 1;
    donors.b = g.last + 1;
    // A donor that cannot be read leaves only this group unresolved (the app's
    // job.rs read_anchors); successful groups, cancellation and engine/sink
    // failures are unaffected.
    auto readDonor = [&](std::size_t ordinal, Frame& out) -> std::string {
      try {
        out = detail::readFrame(source, ordinal);
      } catch (const Error& e) {
        if (e.kind() != ErrorKind::Input) throw;
        return "the donor frame " + number(ordinal) + " could not be read: " + e.what();
      } catch (const std::exception& e) {
        return "the donor frame " + number(ordinal) + " could not be read: " + e.what();
      }
      return std::string();
    };
    std::string unresolved = readDonor(donors.a, donors.frameA);
    if (unresolved.empty()) unresolved = readDonor(donors.b, donors.frameB);
    if (unresolved.empty() && !sameShape(donors.frameA, donors.frameB))
      unresolved = "the donor frames differ in geometry or placement";
    else if (unresolved.empty() && samePixels(donors.frameA, donors.frameB) &&
             !widenDonors(source, job, g, summary.cuts, requested, donors))
      unresolved = "the donor frames are identical and the shot has no distinct donor";
    if (!unresolved.empty()) {
      summary.blocked.push_back({g.first, g.last, unresolved});
      done += g.last - g.first + 1;
      job.progress("interpolating", done, total);
      continue;
    }

    const Image a = straightRgb(donors.frameA), b = straightRgb(donors.frameB);
    const Digest digestA = source.digest(donors.a, donors.frameA);
    const Digest digestB = source.digest(donors.b, donors.frameB);
    const std::size_t span = donors.b - donors.a;
    const std::string where = "frames " + number(g.first) + "-" + number(g.last) + " (donors " + number(donors.a) +
                              " and " + number(donors.b) + "): ";

    auto deliver = [&](std::size_t ordinal, Image image) {
      for (auto& p : image.data) {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
          throw Error(ErrorKind::Engine, where + "the interpolated picture is not finite");
        p[3] = 1.0f;
      }
      const Frame target = detail::readFrame(source, ordinal);
      SolvedFrame solved;
      solved.ordinal = ordinal;
      solved.donorA = donors.a;
      solved.donorB = donors.b;
      solved.engine = options.engine;
      solved.blend = 1.0f;  // explicit requests are full synthesis
      solved.phase = std::clamp(static_cast<float>(ordinal - donors.a) / static_cast<float>(span), 0.0f, 1.0f);
      solved.image = std::move(image);
      solved.placement = target.placement;
      solved.targetDigest = source.digest(ordinal, target);
      solved.donorADigest = digestA;
      solved.donorBDigest = digestB;
      detail::checkCancelled(job);
      try {
        sink.stage(solved, job);
      } catch (const Error&) {
        throw;
      } catch (const std::exception& e) {
        throw Error(ErrorKind::Sink, "the repair delivery rejected frame " + number(ordinal) + ": " + e.what());
      }
      summary.repaired.push_back(ordinal);
      job.progress("interpolating", ++done, total);
    };

    try {
      if (options.engine == Engine::Ffmpeg) {
        std::vector<Image> frames = ffmpeg::interpolateAnchors(a, b, span, cancel);
        for (std::size_t o = g.first; o <= g.last; ++o) deliver(o, std::move(frames.at(o - donors.a - 1)));
      } else {
        for (std::size_t o = g.first; o <= g.last; ++o) {
          detail::checkCancelled(job);
          const float phase = std::clamp(static_cast<float>(o - donors.a) / static_cast<float>(span), 0.0f, 1.0f);
          deliver(o, session->interpolate(a, b, static_cast<double>(phase), cancel));
        }
      }
    } catch (const Error& e) {
      if (e.kind() != ErrorKind::Engine) throw;
      throw Error(ErrorKind::Engine, where + e.what());
    }
  }
  if (session) session->shutdownChecked(cancel);
  detail::checkCancelled(job);
  std::sort(summary.blocked.begin(), summary.blocked.end(),
            [](const NotRepairable& x, const NotRepairable& y) { return x.first < y.first; });
  finish(summary, options.firstNumber);
  return summary;
}

}  // namespace

const char* engineLabel(Engine engine) {
  switch (engine) {
    case Engine::Ffmpeg: return "FFmpeg";
    case Engine::RifeCpu: return "RIFE CPU";
    case Engine::RifeCuda: return "RIFE CUDA";
  }
  return "?";
}

Summary generate(Source& source, const Requests& requests, const GenerateOptions& options, Sink& sink, Job& job) {
  try {
    const Requests snapshot = requests;
    Summary summary = run(source, snapshot, options, sink, job);
    if (!summary.publish) sink.discard();
    return summary;
  } catch (...) {
    sink.discard();
    throw;
  }
}

}  // namespace shiftloom::fr
