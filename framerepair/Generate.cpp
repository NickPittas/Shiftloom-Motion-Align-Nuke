// Publication stays host-owned. Detection, bracket selection and solving live in the shared engine.
#include <algorithm>
#include "framerepair/Internal.h"

namespace shiftloom::fr {
namespace {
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

Summary run(Source& source, const Requests& requests, const GenerateOptions& options, Sink& sink, Job& job, RepairMemory& memory) {
  Summary summary;
  summary.engine = options.engine;
  summary.outOfRange = requests.outOfRange;
  const std::size_t count = source.count();
  if (count > 500001 || requests.ordinals.size() > count)
    throw Error(ErrorKind::Input, "invalid repair request count");
  if (!requests.ordinals.empty()) {
    if (options.firstNumber != source.time().first)
      throw Error(ErrorKind::Input, "the source range changed before generation");
    Analysis analysis;
    detail::execute(source, job, {options.engine, options.analysisWidth}, analysis, memory, &requests, &options, &sink, &summary);
    summary.cuts = std::move(analysis.cuts);
  }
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
    case Engine::GimmCuda: return "GIMM-VFI";
    case Engine::BimCuda: return "BiM-VFI";
  }
  return "?";
}

Summary generate(Source& source, const Requests& requests, const GenerateOptions& options, Sink& sink, Job& job, RepairMemory& memory) {
  try {
    const Requests snapshot = requests;
    Summary summary = run(source, snapshot, options, sink, job, memory);
    if (!summary.publish) sink.discard();
    return summary;
  } catch (...) {
    sink.discard();
    throw;
  }
}

}  // namespace shiftloom::fr
