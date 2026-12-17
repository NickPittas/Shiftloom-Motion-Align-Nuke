// F-1: marker starts / Frames list to one deduplicated request set.
#include <algorithm>
#include <charconv>
#include <limits>

#include "framerepair/FrameRepair.h"

namespace shiftloom::fr {
namespace {

Requests fromSpans(std::vector<FrameSpan> spans, std::int64_t firstNumber, std::size_t count) {
  std::sort(spans.begin(), spans.end(), [](const FrameSpan& a, const FrameSpan& b) { return a.first < b.first; });
  std::vector<FrameSpan> merged;
  for (const FrameSpan& s : spans) {
    if (!merged.empty() && (s.first <= merged.back().last ||
                            (merged.back().last != std::numeric_limits<std::int64_t>::max() &&
                             s.first == merged.back().last + 1)))
      merged.back().last = std::max(merged.back().last, s.last);
    else
      merged.push_back(s);
  }
  Requests out;
  for (const FrameSpan& s : merged) {
    if (!out.normalised.empty()) out.normalised += ',';
    out.normalised += std::to_string(s.first);
    if (s.last != s.first) out.normalised += '-' + std::to_string(s.last);
    if (count == 0) {
      out.outOfRange.push_back(s);
      continue;
    }
    const std::int64_t end = firstNumber + static_cast<std::int64_t>(count) - 1;
    if (s.first < firstNumber) out.outOfRange.push_back({s.first, std::min(s.last, firstNumber - 1)});
    if (s.last > end) out.outOfRange.push_back({std::max(s.first, end + 1), s.last});
    const std::int64_t lo = std::max(s.first, firstNumber), hi = std::min(s.last, end);
    for (std::int64_t n = lo; n <= hi; ++n) out.ordinals.push_back(static_cast<std::size_t>(n - firstNumber));
  }
  return out;
}

bool readNumber(std::string_view text, std::size_t& at, std::int64_t& value) {
  const char* begin = text.data() + at;
  const char* end = text.data() + text.size();
  const auto res = std::from_chars(begin, end, value);
  if (res.ec != std::errc()) return false;
  at += static_cast<std::size_t>(res.ptr - begin);
  return true;
}

}  // namespace

Requests normaliseRequests(const std::vector<std::int64_t>& frameNumbers, std::int64_t firstNumber,
                           std::size_t count) {
  std::vector<FrameSpan> spans;
  spans.reserve(frameNumbers.size());
  for (std::int64_t n : frameNumbers) spans.push_back({n, n});
  return fromSpans(std::move(spans), firstNumber, count);
}

Requests parseFrames(std::string_view text, std::int64_t firstNumber, std::size_t count, std::size_t expansionLimit) {
  auto separator = [](char c) { return c == ',' || c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  std::vector<FrameSpan> spans;
  std::size_t i = 0;
  while (i < text.size()) {
    if (separator(text[i])) {
      ++i;
      continue;
    }
    std::size_t end = i;
    while (end < text.size() && !separator(text[end])) ++end;
    const std::string_view token = text.substr(i, end - i);
    i = end;
    std::size_t at = 0;
    FrameSpan span;
    bool ok = readNumber(token, at, span.first);
    span.last = span.first;
    if (ok && at < token.size()) {
      ok = token[at] == '-';
      ++at;
      ok = ok && readNumber(token, at, span.last) && at == token.size() && span.last >= span.first;
    }
    if (!ok) throw Error(ErrorKind::Input, "Frames list: cannot read '" + std::string(token) + "'");
    if (expansionLimit != static_cast<std::size_t>(-1)) {
      const auto distance = static_cast<std::uint64_t>(span.last) - static_cast<std::uint64_t>(span.first);
      if (distance >= expansionLimit)
        throw Error(ErrorKind::Input, "Frames list exceeds the expanded frame limit.");
      expansionLimit -= static_cast<std::size_t>(distance) + 1;
    }
    spans.push_back(span);
  }
  return fromSpans(std::move(spans), firstNumber, count);
}

}  // namespace shiftloom::fr
