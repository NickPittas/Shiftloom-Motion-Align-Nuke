#include "engine/perf/Coverage.h"

#include <set>
#include <utility>

namespace shiftloom::ma::perf {
namespace {
void bounded(const Timeline& t) {
  if (t.rows.size() > kMaxRows)
    refuse("the clip has " + std::to_string(t.rows.size()) + " frames; the addressable table is limited to " +
           std::to_string(kMaxRows));
}
}  // namespace

DonorTable performanceTable(const Timeline& source) {
  bounded(source);
  DonorTable out;
  std::set<std::pair<std::uint64_t, std::int64_t>> seen;
  std::optional<Rate> rate;
  std::optional<std::uint64_t> reader;
  std::optional<std::int64_t> last;
  for (std::size_t i = 0; i < source.rows.size(); ++i) {
    const RowSample& r = source.rows[i];
    if (r.kind == SampleKind::Held) {
      ++out.held;
    } else if (r.kind == SampleKind::Absent) {
      ++out.absent;
    } else if (r.kind == SampleKind::Unsupported) {
      refuse("the Source chain is unsupported: " + r.why);
    } else {
      if (r.rate.num <= 0 || r.rate.den <= 0) refuse("the Source media rate is not positive");
      if (!rate) rate = r.rate;
      if (*rate != r.rate) refuse("the Source chain mixes several media rates");
      if (!reader) reader = r.sourceId;
      if (*reader != r.sourceId) refuse("the Source chain reads from several nodes");
      if (r.ordinal < 0) refuse("a Source native ordinal is out of range");
      if (last && r.ordinal < *last) refuse("Source runs backwards");
      last = r.ordinal;
      if (seen.insert({r.sourceId, r.ordinal}).second) {
        out.frames.push_back(source.start + static_cast<std::int64_t>(i));
        out.native.push_back(r.ordinal);
      } else {
        ++out.repeats;
      }
    }
  }
  if (out.frames.empty()) refuse("Source has no media frames in the clip range");
  out.rate = *rate;
  return out;
}

std::vector<std::optional<std::int64_t>> targetRows(const Timeline& target) {
  bounded(target);
  std::vector<std::optional<std::int64_t>> rows;
  std::set<std::pair<std::uint64_t, std::int64_t>> seen;
  std::optional<std::int64_t> last;
  for (const RowSample& r : target.rows) {
    if (r.kind == SampleKind::Unsupported) refuse("the Target chain is unsupported: " + r.why);
    if (r.kind != SampleKind::Native) {
      rows.emplace_back(std::nullopt);
      continue;
    }
    if (r.ordinal < 0) refuse("a Target native ordinal is out of range");
    if (last && r.ordinal < *last) refuse("the Target chain runs backwards");
    last = r.ordinal;
    if (seen.insert({r.sourceId, r.ordinal}).second)
      rows.emplace_back(r.ordinal);
    else
      rows.emplace_back(std::nullopt);
  }
  return rows;
}

LegacyDonors legacyDonors(const Timeline& source) {
  LegacyDonors out;
  std::set<std::pair<std::uint64_t, std::int64_t>> seen;
  std::optional<std::int64_t> last;
  std::vector<std::int64_t> frames;
  bool covered = true;
  for (std::size_t i = 0; i < source.rows.size() && covered; ++i) {
    const RowSample& r = source.rows[i];
    if (r.kind == SampleKind::Unsupported) {
      out.unsupported = r.why;
      covered = false;
    } else if (r.kind == SampleKind::Native) {
      if (last && r.ordinal < *last) {
        out.unsupported = "Source runs backwards";
        covered = false;
      }
      last = r.ordinal;
      if (seen.insert({r.sourceId, r.ordinal}).second) frames.push_back(source.start + static_cast<std::int64_t>(i));
    }
  }
  if (covered && frames.empty()) refuse("Source has no media frames in the clip range");
  if (covered && frames.size() >= 2) {
    out.frames = std::move(frames);
  } else {
    for (std::size_t i = 0; i < source.rows.size(); ++i) out.frames.push_back(source.start + static_cast<std::int64_t>(i));
  }
  if (out.frames.empty()) refuse("Source has no media frames in the clip range");
  return out;
}

}  // namespace shiftloom::ma::perf
