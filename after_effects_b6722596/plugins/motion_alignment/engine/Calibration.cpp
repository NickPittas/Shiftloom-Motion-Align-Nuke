// Aggregate-only B3 calibration (plan R6 5.1-5.2, 8.5; T09). Parses ONLY a provisional-winner CSV (schema 2, metric
// ma-metric-2) and reduces it to two robust (median, MAD, threshold) triples. No per-index data leaves this file.
#include "engine/Decision.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "engine/NativeInput.h"

namespace shiftloom::ma {
namespace {

[[noreturn]] void bad(const std::string& m) { throw std::runtime_error("calibration input: " + m); }

template <class T>
std::string num(T v) {
  char buf[64];
  auto r = std::to_chars(buf, buf + sizeof buf, v);
  return std::string(buf, r.ptr);
}

std::vector<std::string> splitComma(const std::string& line) {
  std::vector<std::string> t;
  std::size_t i = 0;
  while (true) {
    const std::size_t j = line.find(',', i);
    if (j == std::string::npos) { t.push_back(line.substr(i)); break; }
    t.push_back(line.substr(i, j - i));
    i = j + 1;
  }
  return t;
}
std::uint64_t pu(const std::string& s, const char* what) {
  std::uint64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad(std::string("bad integer in ") + what + " '" + s + "'");
  return v;
}
std::int64_t pi(const std::string& s, const char* what) {
  std::int64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad(std::string("bad integer in ") + what + " '" + s + "'");
  return v;
}
double pd(const std::string& s, const char* what) {
  double v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size() || !std::isfinite(v))
    bad(std::string("missing or non-finite number in ") + what + " '" + s + "'");
  return v;
}
bool pflag(const std::string& s, const char* what) {
  if (s == "1") return true;
  if (s == "0") return false;
  bad(std::string("bad flag in ") + what + " '" + s + "'");
}
Digest pdig(const std::string& s, const char* what) {
  if (s.size() != 64) bad(std::string("bad digest in ") + what);
  Digest d{};
  auto hv = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < 32; ++i) {
    const int a = hv(s[2 * i]), b = hv(s[2 * i + 1]);
    if (a < 0 || b < 0) bad(std::string("bad digest in ") + what);
    d[i] = static_cast<std::uint8_t>(a * 16 + b);
  }
  return d;
}

// Stable float64 sort, median (even count: arithmetic mean of the two middle values), MAD, threshold.
double medianOf(std::vector<double> v) {
  std::stable_sort(v.begin(), v.end());
  const std::size_t n = v.size();
  if (n % 2 == 1) return v[n / 2];
  return (v[n / 2 - 1] + v[n / 2]) / 2.0;
}
RobustStat robust(const std::vector<double>& v) {
  RobustStat r;
  r.count = v.size();
  r.median = medianOf(v);
  std::vector<double> dev(v.size());
  for (std::size_t i = 0; i < v.size(); ++i) dev[i] = std::fabs(v[i] - r.median);
  r.mad = medianOf(dev);
  r.threshold = r.median + (3.0 * 1.4826) * r.mad;  // zero MAD: threshold == median, no epsilon
  return r;
}

const char* kMetaKeys[] = {"schema", "algorithm", "opencv", "config_sha256", "candidate_record_sha256", "target_sequence_sha256",
                           "source_sequence_sha256", "target_frames", "source_frames", "population", "missing_value", "metric",
                           "temporal_status", "temporal_m"};
const char* kHeader =
    "target_index,target_frame,shot_index,shot_length,option_order,option_kind,donor_a,donor_b,u,safe_fallback,accepted_direct,"
    "fallback_donor,prior_match_donor,spatial,temporal_prev,temporal_next,temporal_m,temporal_status";

}  // namespace

CalibrationStatus calibrateProvisionalTable(const std::string& text, const CalibrationEnvironment& env, CalibrationBundle& out,
                                            std::string& message) {
  try {
    // ---- trailer, digest of the exact pre-trailer bytes ------------------------------------------------------------
    if (text.empty() || text.back() != '\n') bad("table is empty or lacks a final newline");
    const std::size_t endPos = text.rfind("\n# end,");
    if (endPos == std::string::npos) bad("missing '# end' trailer");
    const std::size_t preTrailer = endPos + 1;  // exact bytes before the trailer line
    const std::string trailerLine = text.substr(preTrailer, text.size() - preTrailer - 1);
    if (trailerLine.find('\n') != std::string::npos) bad("trailer is not the last line");
    const std::vector<std::string> tr = splitComma(trailerLine);
    // # end,rows,N,both,a,prev_only,b,next_only,c,not_applicable,d,residual_record_sha256,H,table_sha256,H
    if (tr.size() != 15 || tr[0] != "# end" || tr[1] != "rows" || tr[3] != "both" || tr[5] != "prev_only" || tr[7] != "next_only" ||
        tr[9] != "not_applicable" || tr[11] != "residual_record_sha256" || tr[13] != "table_sha256")
      bad("malformed trailer (schema 2 required)");
    const std::uint64_t tRows = pu(tr[2], "trailer rows");
    TemporalStatusCounts tc;
    tc.both = pu(tr[4], "trailer both");
    tc.prevOnly = pu(tr[6], "trailer prev_only");
    tc.nextOnly = pu(tr[8], "trailer next_only");
    tc.notApplicable = pu(tr[10], "trailer not_applicable");
    const Digest residualRecordSha = pdig(tr[12], "residual_record_sha256");
    const Digest tableSha = pdig(tr[14], "table_sha256");
    {
      Sha256 s;
      s.update(text.data(), preTrailer);
      if (s.finish() != tableSha) bad("table digest mismatch (modified or truncated)");
    }
    // ---- lines -----------------------------------------------------------------------------------------------------
    std::vector<std::string> lines;
    {
      std::size_t i = 0;
      while (i < preTrailer) {
        const std::size_t j = text.find('\n', i);
        lines.push_back(text.substr(i, j - i));
        i = j + 1;
      }
    }
    const std::size_t nMeta = sizeof(kMetaKeys) / sizeof(kMetaKeys[0]);
    if (lines.size() < nMeta + 2) bad("table is too short");
    std::vector<std::string> meta(nMeta);
    for (std::size_t k = 0; k < nMeta; ++k) {
      const std::string prefix = std::string("# ") + kMetaKeys[k] + ",";
      if (lines[k].compare(0, prefix.size(), prefix) != 0) bad(std::string("metadata line '") + kMetaKeys[k] + "' missing or out of order");
      meta[k] = lines[k].substr(prefix.size());
    }
    if (meta[0] != std::string("shiftloom.motion_alignment.provisional_residuals,") + "2") bad("unsupported table schema (expected schema 2)");
    if (meta[1] != kCandidateAlgorithmVersion) bad("candidate algorithm '" + meta[1] + "' differs from this build");
    if (meta[11] != kMetricVersion) bad("metric '" + meta[11] + "' differs from this build's '" + std::string(kMetricVersion) + "'");
    if (meta[9] != "provisional_winner_only,one_row_per_target_frame_with_a_winner") bad("unexpected population declaration");
    if (meta[10] != "NA") bad("unexpected missing-value marker");
    if (meta[12] != "both|prev_only|next_only|not_applicable") bad("unexpected temporal_status vocabulary");
    if (meta[13] != "mean_of_two_edge_means|sole_edge|NA_not_applicable") bad("unexpected temporal_m definition");
    const Digest configSha = pdig(meta[3], "config_sha256");
    const Digest candidateSha = pdig(meta[4], "candidate_record_sha256");
    const Digest targetSeq = pdig(meta[5], "target_sequence_sha256");
    const Digest sourceSeq = pdig(meta[6], "source_sequence_sha256");
    const std::uint64_t targetFrames = pu(meta[7], "target_frames"), sourceFrames = pu(meta[8], "source_frames");
    if (lines[nMeta] != kHeader) bad("column header differs from schema 2");
    // The counts line is the line directly before the trailer, inside the digested bytes.
    const std::string& countsLine = lines.back();
    const std::vector<std::string> cl = splitComma(countsLine);
    if (cl.size() != 9 || cl[0] != "# temporal_status_counts" || cl[1] != "both" || cl[3] != "prev_only" || cl[5] != "next_only" ||
        cl[7] != "not_applicable")
      bad("malformed temporal_status_counts line");
    TemporalStatusCounts declared;
    declared.both = pu(cl[2], "counts both");
    declared.prevOnly = pu(cl[4], "counts prev_only");
    declared.nextOnly = pu(cl[6], "counts next_only");
    declared.notApplicable = pu(cl[8], "counts not_applicable");
    if (declared.both != tc.both || declared.prevOnly != tc.prevOnly || declared.nextOnly != tc.nextOnly ||
        declared.notApplicable != tc.notApplicable)
      bad("counts line differs from the trailer counts");

    // ---- rows ------------------------------------------------------------------------------------------------------
    const std::size_t firstRow = nMeta + 1, endRow = lines.size() - 1;
    const std::uint64_t rows = endRow - firstRow;
    if (rows != tRows) bad("trailer row count differs from the data rows");
    if (rows == 0) bad("no winner rows");
    if (rows != targetFrames) bad("winner rows do not cover every declared Target frame (one winner per Target required)");
    std::vector<double> S, M;
    S.reserve(rows);
    M.reserve(rows);
    TemporalStatusCounts recount;
    std::int64_t lastFrame = 0;
    std::uint64_t curShot = 0, posInShot = 0, shotLen = 0;
    bool haveShot = false;
    for (std::uint64_t r = 0; r < rows; ++r) {
      if ((r & 1023) == 0) throwIfCancelled();
      const std::vector<std::string> t = splitComma(lines[firstRow + r]);
      if (t.size() != 18) bad("row " + num(r) + ": wrong column count");
      if (pu(t[0], "target_index") != r) bad("row " + num(r) + ": target_index is not the row ordinal (one winner per Target in order)");
      const std::int64_t frame = pi(t[1], "target_frame");
      if (r > 0 && frame <= lastFrame) bad("row " + num(r) + ": target_frame is not strictly increasing");
      lastFrame = frame;
      const std::uint64_t shot = pu(t[2], "shot_index");
      const std::uint64_t len = pu(t[3], "shot_length");
      if (len == 0) bad("row " + num(r) + ": empty shot");
      if (!haveShot || shot != curShot) {
        if (haveShot && posInShot != shotLen) bad("row " + num(r) + ": previous shot rows do not match its shot_length");
        if ((!haveShot && shot != 0) || (haveShot && shot != curShot + 1)) bad("row " + num(r) + ": shot_index is not contiguous");
        haveShot = true;
        curShot = shot;
        shotLen = len;
        posInShot = 0;
      } else if (len != shotLen) {
        bad("row " + num(r) + ": shot_length changes inside a shot");
      }
      if (posInShot >= shotLen) bad("row " + num(r) + ": more rows than the shot_length");
      pu(t[4], "option_order");
      const bool dbl = t[5] == "double_warp";
      if (!(t[5] == "direct" || t[5] == "single_warp" || dbl)) bad("row " + num(r) + ": bad option_kind");
      pu(t[6], "donor_a");
      if (dbl) { pu(t[7], "donor_b"); pd(t[8], "u"); }
      else if (t[7] != "NA" || t[8] != "NA") bad("row " + num(r) + ": donor_b/u must be NA for a non-double option");
      for (int c = 9; c <= 12; ++c) pflag(t[c], "flag column");
      const double spatial = pd(t[13], "spatial");
      if (spatial < 0.0) bad("row " + num(r) + ": negative spatial residual");
      const std::string& st = t[17];
      const bool first = posInShot == 0, last = posInShot + 1 == shotLen;
      const char* expect = shotLen == 1 ? "not_applicable" : (first ? "next_only" : (last ? "prev_only" : "both"));
      if (st != expect) bad("row " + num(r) + ": temporal_status '" + st + "' does not match the frame's position in its shot");
      double m = 0.0;
      if (st == "not_applicable") {
        if (t[14] != "NA" || t[15] != "NA" || t[16] != "NA") bad("row " + num(r) + ": singleton must carry NA temporal values");
        ++recount.notApplicable;
      } else if (st == "both") {
        const double p = pd(t[14], "temporal_prev"), n = pd(t[15], "temporal_next");
        m = pd(t[16], "temporal_m");
        if (p < 0.0 || n < 0.0 || m != (p + n) / 2.0) bad("row " + num(r) + ": temporal_m is not the mean of the two edges");
        ++recount.both;
      } else if (st == "prev_only") {
        const double p = pd(t[14], "temporal_prev");
        m = pd(t[16], "temporal_m");
        if (t[15] != "NA" || p < 0.0 || m != p) bad("row " + num(r) + ": prev_only row inconsistent");
        ++recount.prevOnly;
      } else {
        const double n = pd(t[15], "temporal_next");
        m = pd(t[16], "temporal_m");
        if (t[14] != "NA" || n < 0.0 || m != n) bad("row " + num(r) + ": next_only row inconsistent");
        ++recount.nextOnly;
      }
      S.push_back(spatial);
      if (st != "not_applicable") M.push_back(m);
      ++posInShot;
    }
    if (posInShot != shotLen) bad("the last shot has fewer rows than its shot_length");
    if (recount.both != declared.both || recount.prevOnly != declared.prevOnly || recount.nextOnly != declared.nextOnly ||
        recount.notApplicable != declared.notApplicable || recount.sum() != rows)
      bad("declared temporal_status counts differ from the recomputed row counts");

    // ---- environment bindings (only keys that are present are compared) ------------------------------------------------
    struct Bind { const char* key; const Digest* value; };
    const Bind binds[] = {{"target_sequence_sha256", &targetSeq}, {"source_sequence_sha256", &sourceSeq},
                          {"candidate_record_sha256", &candidateSha}, {"residual_record_sha256", &residualRecordSha},
                          {"config_sha256", &configSha}, {"residuals_table_sha256", &tableSha}};
    for (const char* required : {"target_sequence_sha256", "source_sequence_sha256"})
      if (env.bindings.find(required) == env.bindings.end()) bad(std::string("environment ") + required + " is required");
    for (const Bind& b : binds) {
      const auto it = env.bindings.find(b.key);
      if (it != env.bindings.end() && it->second != toHex(*b.value))
        bad(std::string("environment ") + b.key + " does not match the residual table");
    }

    // ---- aggregate ---------------------------------------------------------------------------------------------------
    if (M.empty()) {
      message = "BLOCKED: no temporally applicable provisional winner exists, so no M threshold can be derived (no default is supplied)";
      return CalibrationStatus::Blocked;
    }
    out = CalibrationBundle{};
    out.spatial = robust(S);
    out.temporal = robust(M);
    out.targetFrames = targetFrames;
    out.sourceFrames = sourceFrames;
    out.winnerRows = rows;
    out.statusCounts = recount;
    out.tableSha = tableSha;
    out.residualRecordSha = residualRecordSha;
    out.candidateRecordSha = candidateSha;
    out.configSha = configSha;
    out.targetSequenceSha = targetSeq;
    out.sourceSequenceSha = sourceSeq;
    out.environmentSha = env.sha;
    Sha256 full;
    full.update(text.data(), text.size());
    out.tableFileSha = full.finish();
    return CalibrationStatus::Ok;
  } catch (const Cancelled&) {
    throw;
  } catch (const std::exception& e) {
    message = e.what();
    return CalibrationStatus::InvalidInput;
  }
}

std::string calibrationBundleJson(const CalibrationBundle& b) {
  auto stat = [](const RobustStat& r, const char* extra) {
    return std::string("{\n    \"count\": ") + num(r.count) + ",\n    \"median\": " + num(r.median) + ",\n    \"mad\": " + num(r.mad) +
           ",\n    \"threshold\": " + num(r.threshold) + extra + "\n  }";
  };
  std::string j = "{\n";
  j += std::string("  \"schema\": \"") + kCalibrationBundleSchema + "\",\n";
  j += "  \"schema_version\": 1,\n";
  j += std::string("  \"algorithm\": \"") + kCalibrationAlgorithm + "\",\n";
  j += std::string("  \"metric_version\": \"") + kMetricVersion + "\",\n";
  j += std::string("  \"candidate_algorithm\": \"") + kCandidateAlgorithmVersion + "\",\n";
  j += "  \"table_schema_version\": 2,\n";
  j += "  \"rule\": {\"threshold\": \"median + 3 * 1.4826 * MAD\", \"sigma_multiplier\": 3, \"mad_scale\": 1.4826, \"epsilon\": 0},\n";
  j += "  \"spatial\": " + stat(b.spatial, "") + ",\n";
  j += "  \"temporal\": " + stat(b.temporal, "") + ",\n";
  j += "  \"counts\": {\n";
  j += "    \"target_frames\": " + num(b.targetFrames) + ",\n";
  j += "    \"source_frames\": " + num(b.sourceFrames) + ",\n";
  j += "    \"spatial_comparisons\": " + num(b.spatial.count) + ",\n";
  j += "    \"temporal_comparisons\": " + num(b.temporal.count) + ",\n";
  j += "    \"temporal_not_applicable\": " + num(b.statusCounts.notApplicable) + ",\n";
  j += "    \"temporal_status\": {\"both\": " + num(b.statusCounts.both) + ", \"prev_only\": " + num(b.statusCounts.prevOnly) +
       ", \"next_only\": " + num(b.statusCounts.nextOnly) + ", \"not_applicable\": " + num(b.statusCounts.notApplicable) + "}\n";
  j += "  },\n";
  j += "  \"inputs\": {\n";
  j += "    \"residuals_table_sha256\": \"" + toHex(b.tableSha) + "\",\n";
  j += "    \"residuals_file_sha256\": \"" + toHex(b.tableFileSha) + "\",\n";
  j += "    \"residual_record_sha256\": \"" + toHex(b.residualRecordSha) + "\",\n";
  j += "    \"candidate_record_sha256\": \"" + toHex(b.candidateRecordSha) + "\",\n";
  j += "    \"config_sha256\": \"" + toHex(b.configSha) + "\",\n";
  j += "    \"target_sequence_sha256\": \"" + toHex(b.targetSequenceSha) + "\",\n";
  j += "    \"source_sequence_sha256\": \"" + toHex(b.sourceSequenceSha) + "\",\n";
  j += "    \"environment_sha256\": \"" + toHex(b.environmentSha) + "\"\n";
  j += "  }\n}\n";
  return j;
}

}  // namespace shiftloom::ma
