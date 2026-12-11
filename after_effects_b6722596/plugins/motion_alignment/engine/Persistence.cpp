// MA1 candidate / residual persistence (plan R6 sec. 11, engine contract sec. 9; T09 unit 3).
//
// Text records, locale-independent std::to_chars/from_chars, no absolute paths, no wall-clock values.
//   @E  MA1E exact comparable projection: identities, shot tables, structural decisions/options, exact counters
//   @P  MA1P continuous observations: scores, residuals, exposures, field digests, winner planes, peaks
//   @L  MA1L host-local provenance: manifest file hash, generation/candidate tokens
#include "engine/Decision.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>

#include <opencv2/core/version.hpp>

#include "engine/NativeInput.h"

namespace shiftloom::ma {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void bad(const std::string& m) { throw std::runtime_error("MA1 record: " + m); }

template <class T>
std::string num(T v) {
  char buf[64];
  auto r = std::to_chars(buf, buf + sizeof buf, v);
  return std::string(buf, r.ptr);
}
std::string flag(bool b) { return b ? "1" : "0"; }
std::string idxOrDash(bool has, std::uint64_t v) { return has ? num(v) : std::string("-"); }

class Out {
public:
  explicit Out(const fs::path& f) : path_(f), out_(f, std::ios::binary | std::ios::trunc) {
    if (!out_) throw std::runtime_error("cannot create file: " + f.u8string());
  }
  void put(const std::string& s) {
    out_.write(s.data(), static_cast<std::streamsize>(s.size()));
    sha_.update(s.data(), s.size());
    if (!out_) throw std::runtime_error("write failed (disk full?): " + path_.u8string());
  }
  Digest hash() { Sha256 c = sha_; return c.finish(); }
  void close() {
    out_.flush();
    if (!out_) throw std::runtime_error("flush failed: " + path_.u8string());
    out_.close();
  }

private:
  fs::path path_;
  std::ofstream out_;
  Sha256 sha_;
};

// ---- parsing helpers ---------------------------------------------------------------------------------

using Tokens = std::vector<std::string>;

Tokens split(const std::string& line) {
  Tokens t;
  std::size_t i = 0;
  while (i < line.size()) {
    std::size_t j = line.find(' ', i);
    if (j == std::string::npos) j = line.size();
    t.push_back(line.substr(i, j - i));
    i = j + 1;
  }
  return t;
}

std::uint64_t pu(const std::string& s) {
  std::uint64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad("bad integer '" + s + "'");
  return v;
}
std::int64_t pi(const std::string& s) {
  std::int64_t v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad("bad integer '" + s + "'");
  return v;
}
double pd(const std::string& s) {
  double v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad("bad number '" + s + "'");
  return v;
}
float pf(const std::string& s) {
  float v = 0;
  auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) bad("bad number '" + s + "'");
  return v;
}
bool pb(const std::string& s) {
  if (s == "1") return true;
  if (s == "0") return false;
  bad("bad flag '" + s + "'");
}
std::uint32_t pidx(const std::string& s, bool& has) {
  if (s == "-") { has = false; return 0; }
  has = true;
  const std::uint64_t v = pu(s);
  if (v > 0xFFFFFFFFull) bad("index out of range");
  return static_cast<std::uint32_t>(v);
}
Digest pdig(const std::string& s) {
  if (s.size() != 64) bad("bad digest '" + s + "'");
  Digest d{};
  auto hv = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < 32; ++i) {
    const int a = hv(s[2 * i]), b = hv(s[2 * i + 1]);
    if (a < 0 || b < 0) bad("bad digest '" + s + "'");
    d[i] = static_cast<std::uint8_t>(a * 16 + b);
  }
  return d;
}
void need(const Tokens& t, std::size_t n, const char* what) {
  if (t.size() != n) bad(std::string("wrong token count for ") + what);
}

struct CtrDef { const char* name; std::uint64_t AnalysisCounters::*m; };
const CtrDef kAnalysisExact[] = {
    {"targetFrames", &AnalysisCounters::targetFrames}, {"sourceFrames", &AnalysisCounters::sourceFrames},
    {"pairsExpected", &AnalysisCounters::pairsExpected}, {"pairsCompared", &AnalysisCounters::pairsCompared},
    {"pairsExcludedNonFinite", &AnalysisCounters::pairsExcludedNonFinite}, {"tileCount", &AnalysisCounters::tileCount},
    {"descriptorBuilds", &AnalysisCounters::descriptorBuilds}, {"qPlaneReads", &AnalysisCounters::qPlaneReads},
    {"fPlaneReads", &AnalysisCounters::fPlaneReads}, {"appearanceDistances", &AnalysisCounters::appearanceDistances},
    {"exposureBandBuilds", &AnalysisCounters::exposureBandBuilds},
    {"exposureCandidateEvals", &AnalysisCounters::exposureCandidateEvals},
    {"spoolBytesWritten", &AnalysisCounters::spoolBytesWritten}, {"spoolBytesRead", &AnalysisCounters::spoolBytesRead},
    {"spoolFileBytes", &AnalysisCounters::spoolFileBytes}, {"seeds", &AnalysisCounters::seeds},
    {"chainAnchors", &AnalysisCounters::chainAnchors}, {"intervals", &AnalysisCounters::intervals},
    {"degenerateIntervals", &AnalysisCounters::degenerateIntervals},
    {"intervalRowsForward", &AnalysisCounters::intervalRowsForward},
    {"intervalRowsBackward", &AnalysisCounters::intervalRowsBackward},
    {"bidirectionalAccepted", &AnalysisCounters::bidirectionalAccepted},
    {"fineBandBuilds", &AnalysisCounters::fineBandBuilds}, {"fineComparisons", &AnalysisCounters::fineComparisons},
    {"fineChecked", &AnalysisCounters::fineChecked}, {"fineRejected", &AnalysisCounters::fineRejected},
    {"safeDonorBandBuilds", &AnalysisCounters::safeDonorBandBuilds},
    {"safeDonorComparisons", &AnalysisCounters::safeDonorComparisons},
    {"orderContradictions", &AnalysisCounters::orderContradictions},
    {"targetCuts17", &AnalysisCounters::targetCuts17}, {"sourceCuts17", &AnalysisCounters::sourceCuts17},
    {"targetCuts20", &AnalysisCounters::targetCuts20}, {"sourceCuts20", &AnalysisCounters::sourceCuts20},
    {"declaredBoundBytes", &AnalysisCounters::declaredBoundBytes}};
const CtrDef kAnalysisObserved[] = {{"peakEngineBytes", &AnalysisCounters::peakEngineBytes},
                                    {"peakObservedLiveBytes", &AnalysisCounters::peakObservedLiveBytes}};

struct RCtrDef { const char* name; std::uint64_t ReconstructionCounters::*m; };
const RCtrDef kReconExact[] = {
    {"disCalls", &ReconstructionCounters::disCalls}, {"fieldsInjected", &ReconstructionCounters::fieldsInjected},
    {"fieldBytes", &ReconstructionCounters::fieldBytes}, {"rendersDirect", &ReconstructionCounters::rendersDirect},
    {"rendersSingleWarp", &ReconstructionCounters::rendersSingleWarp},
    {"rendersDoubleWarp", &ReconstructionCounters::rendersDoubleWarp}, {"rowRemaps", &ReconstructionCounters::rowRemaps},
    {"nativeFramesLoaded", &ReconstructionCounters::nativeFramesLoaded},
    {"nativeBytesLoaded", &ReconstructionCounters::nativeBytesLoaded},
    {"optionsBuilt", &ReconstructionCounters::optionsBuilt}, {"optionsInvalid", &ReconstructionCounters::optionsInvalid},
    {"rejectedPairs", &ReconstructionCounters::rejectedPairs},
    {"lumaPlanesBuilt", &ReconstructionCounters::lumaPlanesBuilt}, {"qPlaneReads", &ReconstructionCounters::qPlaneReads},
    {"fPlaneReads", &ReconstructionCounters::fPlaneReads}};

}  // namespace

// ---- configuration identity ---------------------------------------------------------------------------

std::string candidateConfigText() {
  std::string t;
  t += std::string("algorithm ") + kCandidateAlgorithmVersion + "\n";
  t += "analysis ma-analysis-correspondence-1\n";
  t += "reconstruction ma-reconstruction-1\n";
  t += std::string("opencv ") + CV_VERSION + "\n";
  t += "proxy q 640 360 f 960 540 y8 row_order bottom_to_top\n";
  t += "dis preset_medium target_to_donor q_y8 single_thread\n";
  t += "sampler pixel_center_absolute inter_linear border_reflect_101 full_source_format outside_bbox_plus_zero\n";
  t += "options order per_donor direct,single_warp then_double_warp penalty 1 1.01 1.02 ties earliest\n";
  t += std::string("metric ") + kMetricVersion + "\n";
  t += "lattice orientation top_down (stored rows bottom_to_top; stored first row = (H-1-r0) mod 2)\n";
  t += "ladder feature y-0.7*G3 weights 0.15+clip(G1.6(motion),0,15) sample top_down rows 0 step 2 cols 0 step 2\n";
  t += "spatial residual abs(r-0.65*G4(r)) weights 0.25+min(G1(motion),20)+0.1*min(lap,20) sample top_down rows 1 step 2 cols 1 step 2\n";
  t += "temporal edge residual abs(diff(out)-diff(target)) same_shot_edges frozen_provisional_neighbors center_target_weights sample top_down rows 1 step 2 cols 1 step 2 edge_mean float64\n";
  t += "temporal reducer two_edges mean_of_two_edge_means(double); sole_edge_at_shot_boundary unchanged; singleton not_applicable; missing_stale_nonfinite invalid\n";
  t += "luma output y8 canonical float(y8) target float(y8) winner_planes float(y8) f32le\n";
  t += "pass1 evidence per_frame completed has_winner winner_sha256 required_by_residuals\n";
  return t;
}
Digest candidateConfigId() {
  const std::string t = candidateConfigText();
  Sha256 s;
  s.update(t.data(), t.size());
  return s.finish();
}

// ---- candidate writer ---------------------------------------------------------------------------------------

struct CandidateRecordWriter::Impl {
  fs::path dir;
  enum Part { EHead, EOpts, ETail, PHead, POpts, PTail, L, Count };
  std::unique_ptr<std::ofstream> parts[Count];
  fs::path names[Count];
  bool headDone = false;
  std::string manifestSha, generation, token;

  void open() {
    for (int i = 0; i < Count; ++i) {
      names[i] = dir / ("part-" + std::to_string(i) + ".txt");
      parts[i].reset(new std::ofstream(names[i], std::ios::binary | std::ios::trunc));
      if (!*parts[i]) throw std::runtime_error("cannot create record part: " + names[i].u8string());
    }
  }
  void w(Part p, const std::string& s) {
    parts[p]->write(s.data(), static_cast<std::streamsize>(s.size()));
    if (!*parts[p]) throw std::runtime_error("write failed (disk full?): " + names[p].u8string());
  }
  void removeAll() {
    for (int i = 0; i < Count; ++i) {
      if (parts[i]) parts[i]->close();
      std::error_code ec;
      fs::remove(names[i], ec);
    }
  }
};

CandidateRecordWriter::CandidateRecordWriter(const fs::path& stageDir) : impl_(new Impl) {
  impl_->dir = stageDir;
  impl_->open();
}
CandidateRecordWriter::~CandidateRecordWriter() {
  impl_->removeAll();
  delete impl_;
}

void CandidateRecordWriter::writeHead(const RoleIdentity (&roles)[2], const CorrespondenceResult& corr,
                                      const std::string& manifestSha, const std::string& generation,
                                      const std::string& token) {
  Impl& m = *impl_;
  m.manifestSha = manifestSha;
  m.generation = generation;
  m.token = token;
  using P = Impl;
  m.w(P::EHead, std::string("algorithm ") + kCandidateAlgorithmVersion + "\n");
  m.w(P::EHead, std::string("opencv ") + CV_VERSION + "\n");
  m.w(P::EHead, "contract plan-r6 engine-contract-r1\n");
  m.w(P::EHead, std::string("metric ") + kMetricVersion + "\n");
  m.w(P::EHead, "config " + toHex(candidateConfigId()) + "\n");
  for (int r = 0; r < 2; ++r) {
    const RoleIdentity& id = roles[r];
    m.w(P::EHead, "role " + id.role + " " + num(id.frameNumbers.size()) + " " + num(id.firstFrame) + " " + toHex(id.sequence) + "\n");
  }
  for (int r = 0; r < 2; ++r) {
    const RoleIdentity& id = roles[r];
    for (std::size_t i = 0; i < id.frameNumbers.size(); ++i)
      m.w(P::EHead, "frame " + id.role + " " + num(i) + " " + num(id.frameNumbers[i]) + " " + toHex(id.frameIdentity[i]) +
                        " " + num(id.time[i].num) + " " + num(id.time[i].den) + "\n");
  }
  m.w(P::EHead, "shots target " + num(corr.targetShots.size()) + "\n");
  for (std::size_t k = 0; k < corr.targetShots.size(); ++k)
    m.w(P::EHead, "shot target " + num(k) + " " + num(corr.targetShots[k].begin) + " " + num(corr.targetShots[k].end) + "\n");
  m.w(P::EHead, "shots source " + num(corr.sourceShots.size()) + "\n");
  for (std::size_t k = 0; k < corr.sourceShots.size(); ++k)
    m.w(P::EHead, "shot source " + num(k) + " " + num(corr.sourceShots[k].begin) + " " + num(corr.sourceShots[k].end) + "\n");
  for (const ShotCorrespondence& c : corr.shotCorrespondence)
    m.w(P::EHead, "shotcorr " + num(c.targetShot) + " " + idxOrDash(c.hasSourceShot, c.sourceShot) + " " +
                      num(static_cast<unsigned>(c.kind)) + "\n");
  for (const TargetDecision& d : corr.decisions) {
    m.w(P::EHead, "decision " + num(d.targetIndex) + " " + num(static_cast<unsigned>(d.status)) + " " +
                      num(static_cast<unsigned>(d.evidence)) + " " + idxOrDash(d.hasMatch, d.matchSourceIndex) + " " +
                      flag(d.fineChecked) + " " + num(d.fineRank) + " " + num(d.fineBestIndex) + " " + num(d.targetShot) + " " +
                      idxOrDash(d.hasSourceShot, d.sourceShot) + " " + flag(d.mixed) + " " + flag(d.orderContradiction) + " " +
                      idxOrDash(d.hasSafeDonor, d.safeDonorIndex) + " " + idxOrDash(d.hasRejectedMatch, d.rejectedSourceIndex) + " " +
                      num(static_cast<unsigned>(d.rejectedEvidence)) + " " + flag(d.marginValid) + " " + flag(d.fallbackDonor) + " " +
                      num(d.donors.size()) + "\n");
    for (std::size_t k = 0; k < d.donors.size(); ++k) {
      const DonorCandidate& c = d.donors[k];
      m.w(P::EHead, "donor " + num(d.targetIndex) + " " + num(k) + " " + num(c.sourceIndex) + " " +
                        num(static_cast<unsigned>(c.origin)) + " " + num(c.exposureOrder) + " " + flag(c.sameShot) + " " +
                        flag(c.exposureGatePassed) + " " + flag(c.isPriorMatch) + " " + num(c.targetShot) + " " +
                        num(c.sourceShot) + " " + flag(c.exposureValid) + "\n");
    }
  }
  // MA1P head: continuous analysis observations.
  for (std::size_t j = 0; j < corr.sourceExposure.size(); ++j) {
    const ExposureFit& e = corr.sourceExposure[j];
    m.w(P::PHead, "exposure " + num(j) + " " + flag(e.valid) + " " + num(e.position) + " " + num(e.interval) + " " +
                      num(e.alpha) + " " + num(e.score) + " " + num(e.candidates) + "\n");
  }
  for (std::size_t i = 0; i < corr.targetChange.size(); ++i) m.w(P::PHead, "change target " + num(i) + " " + num(corr.targetChange[i]) + "\n");
  for (std::size_t i = 0; i < corr.sourceChange.size(); ++i) m.w(P::PHead, "change source " + num(i) + " " + num(corr.sourceChange[i]) + "\n");
  for (const TargetDecision& d : corr.decisions) {
    m.w(P::PHead, "pdecision " + num(d.targetIndex) + " " + num(d.matchScore) + " " + num(d.matchMargin) + " " +
                      num(d.fineError) + " " + num(d.fineBestError) + " " + num(d.safeDonorFineError) + " " + num(d.rejectedScore) + "\n");
    for (std::size_t k = 0; k < d.donors.size(); ++k)
      m.w(P::PHead, "pdonor " + num(d.targetIndex) + " " + num(k) + " " + num(d.donors[k].confidence) + " " + num(d.donors[k].exposure) + "\n");
  }
  for (const CtrDef& c : kAnalysisExact) m.w(P::ETail, std::string("ctr ") + c.name + " " + num(corr.counters.*c.m) + "\n");
  for (const CtrDef& c : kAnalysisObserved) m.w(P::PTail, std::string("pctr ") + c.name + " " + num(corr.counters.*c.m) + "\n");
  m.headDone = true;
}

void CandidateRecordWriter::addFrame(std::size_t index, const CandidateFrameRecord& f) {
  Impl& m = *impl_;
  using P = Impl;
  if (!f.pass1Complete) throw std::runtime_error("record writer: pass 1 is not complete for frame " + num(index));
  m.w(P::EOpts, "p1 " + num(index) + " 1 " + flag(f.hasWinnerFile) + "\n");
  m.w(P::EOpts, "frameopt " + num(index) + " " + flag(f.noOptions) + " " + flag(f.oneFrameShot) + " " + num(f.options.size()) +
                    " " + num(f.rejected.size()) + "\n");
  for (const CandidateOption& o : f.options)
    m.w(P::EOpts, "opt " + num(index) + " " + num(o.order) + " " + num(static_cast<unsigned>(o.kind)) + " " + num(o.donorCount) +
                      " " + num(o.donor[0]) + " " + num(o.donor[1]) + " " + num(o.u) + " " + flag(o.safeFallback) + " " +
                      flag(o.acceptedDirectRecheck) + " " + flag(o.valid) + " " + num(o.fieldCount) + "\n");
  for (const RejectedPair& r : f.rejected)
    m.w(P::EOpts, "rej " + num(index) + " " + num(r.sourceIndex) + " " + num(static_cast<unsigned>(r.reason)) + " " + flag(r.warpOnly) + "\n");
  for (const CandidateOption& o : f.options) {
    std::string line = "popt " + num(index) + " " + num(o.order) + " " + num(o.ladderBase) + " " + num(o.ladderScore) + " " +
                       flag(o.spatialValid) + " " + num(o.spatial) + " " + toHex(o.lumaDigest) + " " + num(o.fieldCount);
    for (unsigned k = 0; k < o.fieldCount; ++k)
      line += " " + num(o.fields[k].sourceIndex) + " " + toHex(o.fields[k].digest) + " " + num(o.fields[k].bytes) + " " + flag(o.fields[k].injected);
    m.w(P::POpts, line + "\n");
  }
  if (f.hasWinnerFile)
    m.w(P::POpts, "win " + num(index) + " " + num(f.provisionalWinner) + " " + f.winnerRel + " " + toHex(f.winnerSha) + " " + num(f.winnerBytes) + "\n");
  else
    m.w(P::POpts, "win " + num(index) + " - - - 0\n");
}

Digest CandidateRecordWriter::finish(const ReconstructionCounters& recon, const fs::path& outFile) {
  Impl& m = *impl_;
  using P = Impl;
  if (!m.headDone) throw std::runtime_error("record writer: head missing");
  for (const RCtrDef& c : kReconExact) m.w(P::ETail, std::string("rctr ") + c.name + " " + num(recon.*c.m) + "\n");
  m.w(P::PTail, "prctr peakBytes " + num(recon.peakBytes) + "\n");
  m.w(P::L, "manifest_sha256 " + m.manifestSha + "\n");
  m.w(P::L, "generation " + m.generation + "\n");
  m.w(P::L, "candidate_token " + m.token + "\n");
  m.w(P::L, "endian le\n");
  for (int i = 0; i < P::Count; ++i) {
    m.parts[i]->flush();
    if (!*m.parts[i]) throw std::runtime_error("flush failed: " + m.names[i].u8string());
    m.parts[i]->close();
  }
  Out out(outFile);
  out.put(std::string(kCandidateRecordMagic) + "\n");
  auto copy = [&](int p) {
    std::ifstream in(m.names[p], std::ios::binary);
    if (!in) throw std::runtime_error("cannot reopen record part");
    std::string buf(1 << 16, '\0');
    while (in) {
      throwIfCancelled();
      in.read(&buf[0], static_cast<std::streamsize>(buf.size()));
      const std::streamsize n = in.gcount();
      if (n > 0) out.put(buf.substr(0, static_cast<std::size_t>(n)));
    }
    if (!in.eof()) throw std::runtime_error("record part read error");
  };
  out.put("@E\n");
  copy(P::EHead); copy(P::EOpts); copy(P::ETail);
  out.put("@P\n");
  copy(P::PHead); copy(P::POpts); copy(P::PTail);
  out.put("@L\n");
  copy(P::L);
  const Digest d = out.hash();
  out.put("@END " + toHex(d) + "\n");
  out.close();
  return d;
}

// ---- candidate parser ------------------------------------------------------------------------------------------

CandidateRecord parseCandidateRecord(const std::string& text) {
  const std::size_t endPos = text.rfind("@END ");
  if (endPos == std::string::npos || (endPos != 0 && text[endPos - 1] != '\n')) bad("missing @END trailer");
  const std::string trailer = text.substr(endPos + 5);
  if (trailer.size() != 65 || trailer[64] != '\n') bad("malformed @END trailer");
  {
    Sha256 s;
    s.update(text.data(), endPos);
    if (s.finish() != pdig(trailer.substr(0, 64))) bad("record hash mismatch (file modified or truncated)");
  }
  CandidateRecord rec;
  rec.recordSha = pdig(trailer.substr(0, 64));
  std::istringstream in(text.substr(0, endPos));
  std::string line;
  if (!std::getline(in, line) || line != kCandidateRecordMagic) bad("unsupported magic/version (expected '" + std::string(kCandidateRecordMagic) + "')");
  char section = 0;
  std::size_t nt = 0, ns = 0;
  bool haveRoles = false, haveMetric = false;
  std::vector<std::uint8_t> p1Has;  // 2 = not seen, 0/1 = has winner
  std::uint64_t p1Seen = 0;
  CorrespondenceResult& corr = rec.corr;
  std::uint64_t ctrSeen = 0, rctrSeen = 0, decSeen = 0, foSeen = 0, winSeen = 0, expSeen = 0;
  while (std::getline(in, line)) {
    if (line.empty()) bad("empty line");
    if (line[0] == '@') {
      if (line == "@E") section = 'E'; else if (line == "@P") section = 'P'; else if (line == "@L") section = 'L';
      else bad("unknown section " + line);
      continue;
    }
    const Tokens t = split(line);
    const std::string& k = t[0];
    if (section == 'E') {
      if (k == "algorithm") { need(t, 2, "algorithm"); rec.algorithm = t[1]; }
      else if (k == "opencv") { need(t, 2, "opencv"); rec.opencv = t[1]; }
      else if (k == "contract") { /* informational */ }
      else if (k == "metric") {
        need(t, 2, "metric");
        if (t[1] != kMetricVersion)
          bad("record metric '" + t[1] + "' differs from this build's '" + std::string(kMetricVersion) + "' (old luma/lattice/temporal definition; re-run candidates)");
        haveMetric = true;
      }
      else if (k == "p1") {
        need(t, 4, "p1");
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("p1 index");
        if (p1Has[i] != 2) bad("duplicate p1 line");
        const bool done = pb(t[2]);
        p1Has[i] = pb(t[3]) ? 1 : 0;
        rec.frames[i].pass1Complete = done;
        ++p1Seen;
      }
      else if (k == "config") { need(t, 2, "config"); rec.configId = pdig(t[1]); }
      else if (k == "role") {
        need(t, 5, "role");
        const int r = t[1] == "target" ? 0 : (t[1] == "source" ? 1 : -1);
        if (r < 0 || (r == 1 && rec.roles[0].role.empty())) bad("role order");
        RoleIdentity& id = rec.roles[r];
        id.role = t[1];
        const std::size_t n = pu(t[2]);
        id.firstFrame = pi(t[3]);
        id.sequence = pdig(t[4]);
        id.frameNumbers.assign(n, 0);
        id.frameIdentity.assign(n, Digest{});
        id.time.assign(n, Rational{});
        (r == 0 ? nt : ns) = n;
        if (r == 1) {
          haveRoles = true;
          corr.decisions.assign(nt, TargetDecision{});
          corr.sourceExposure.assign(ns, ExposureFit{});
          corr.targetChange.assign(nt, 0.0);
          corr.sourceChange.assign(ns, 0.0);
          rec.frames.assign(nt, CandidateFrameRecord{});
          p1Has.assign(nt, 2);
        }
      } else if (k == "frame") {
        if (!haveRoles) bad("frame before roles");
        need(t, 7, "frame");
        const int r = t[1] == "target" ? 0 : (t[1] == "source" ? 1 : -1);
        if (r < 0) bad("frame role");
        RoleIdentity& id = rec.roles[r];
        const std::size_t i = pu(t[2]);
        if (i >= id.frameNumbers.size()) bad("frame index out of range");
        id.frameNumbers[i] = pi(t[3]);
        id.frameIdentity[i] = pdig(t[4]);
        id.time[i] = Rational{pi(t[5]), pi(t[6])};
      } else if (k == "shots") {
        need(t, 3, "shots");
        (t[1] == "target" ? corr.targetShots : corr.sourceShots).assign(pu(t[2]), ShotSpan{});
      } else if (k == "shot") {
        need(t, 5, "shot");
        auto& v = t[1] == "target" ? corr.targetShots : corr.sourceShots;
        const std::size_t s = pu(t[2]);
        if (s >= v.size()) bad("shot index");
        v[s] = ShotSpan{static_cast<std::uint32_t>(pu(t[3])), static_cast<std::uint32_t>(pu(t[4]))};
      } else if (k == "shotcorr") {
        need(t, 4, "shotcorr");
        ShotCorrespondence c;
        c.targetShot = static_cast<std::uint32_t>(pu(t[1]));
        c.sourceShot = pidx(t[2], c.hasSourceShot);
        c.kind = static_cast<ShotCorrespondenceKind>(pu(t[3]));
        corr.shotCorrespondence.push_back(c);
      } else if (k == "decision") {
        need(t, 18, "decision");
        ++decSeen;
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("decision index");
        TargetDecision& d = corr.decisions[i];
        d.targetIndex = static_cast<std::uint32_t>(i);
        d.targetFrame = rec.roles[0].frameNumbers[i];
        d.status = static_cast<MatchStatus>(pu(t[2]));
        d.evidence = static_cast<MatchEvidence>(pu(t[3]));
        d.matchSourceIndex = pidx(t[4], d.hasMatch);
        d.fineChecked = pb(t[5]);
        d.fineRank = static_cast<std::uint32_t>(pu(t[6]));
        d.fineBestIndex = static_cast<std::uint32_t>(pu(t[7]));
        d.targetShot = static_cast<std::uint32_t>(pu(t[8]));
        d.sourceShot = pidx(t[9], d.hasSourceShot);
        d.mixed = pb(t[10]);
        d.orderContradiction = pb(t[11]);
        d.safeDonorIndex = pidx(t[12], d.hasSafeDonor);
        d.rejectedSourceIndex = pidx(t[13], d.hasRejectedMatch);
        d.rejectedEvidence = static_cast<MatchEvidence>(pu(t[14]));
        d.marginValid = pb(t[15]);
        d.fallbackDonor = pb(t[16]);
        d.donors.assign(pu(t[17]), DonorCandidate{});
        if (d.hasMatch && d.matchSourceIndex >= ns) bad("match donor out of range");
        if (d.hasMatch) d.matchSourceFrame = rec.roles[1].frameNumbers[d.matchSourceIndex];
        if (d.hasSafeDonor && d.safeDonorIndex >= ns) bad("safe donor out of range");
        if (d.hasSafeDonor) d.safeDonorFrame = rec.roles[1].frameNumbers[d.safeDonorIndex];
        if (d.hasRejectedMatch && d.rejectedSourceIndex >= ns) bad("rejected donor out of range");
        if (d.hasRejectedMatch) d.rejectedSourceFrame = rec.roles[1].frameNumbers[d.rejectedSourceIndex];
      } else if (k == "donor") {
        need(t, 12, "donor");
        const std::size_t i = pu(t[1]), q = pu(t[2]);
        if (i >= nt || q >= corr.decisions[i].donors.size()) bad("donor index");
        DonorCandidate& c = corr.decisions[i].donors[q];
        c.sourceIndex = static_cast<std::uint32_t>(pu(t[3]));
        if (c.sourceIndex >= ns) bad("donor source out of range");
        c.sourceFrame = rec.roles[1].frameNumbers[c.sourceIndex];
        c.origin = static_cast<DonorOrigin>(pu(t[4]));
        c.exposureOrder = static_cast<std::uint32_t>(pu(t[5]));
        c.sameShot = pb(t[6]);
        c.exposureGatePassed = pb(t[7]);
        c.isPriorMatch = pb(t[8]);
        c.targetShot = static_cast<std::uint32_t>(pu(t[9]));
        c.sourceShot = static_cast<std::uint32_t>(pu(t[10]));
        c.exposureValid = pb(t[11]);
      } else if (k == "frameopt") {
        need(t, 6, "frameopt");
        ++foSeen;
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("frameopt index");
        CandidateFrameRecord& f = rec.frames[i];
        f.noOptions = pb(t[2]);
        f.oneFrameShot = pb(t[3]);
        f.options.assign(pu(t[4]), CandidateOption{});
        f.rejected.assign(pu(t[5]), RejectedPair{});
        for (auto& o : f.options) o.order = 0xFFFFFFFFu;  // filled by opt lines
        for (auto& r : f.rejected) r.sourceIndex = 0xFFFFFFFFu;
      } else if (k == "opt") {
        need(t, 12, "opt");
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("opt index");
        CandidateFrameRecord& f = rec.frames[i];
        const std::size_t o = pu(t[2]);
        if (o >= f.options.size() || f.options[o].order != 0xFFFFFFFFu) bad("opt order");
        CandidateOption& c = f.options[o];
        c.order = static_cast<std::uint32_t>(o);
        c.kind = static_cast<OptionKind>(pu(t[3]));
        c.donorCount = static_cast<unsigned>(pu(t[4]));
        c.donor[0] = static_cast<std::uint32_t>(pu(t[5]));
        c.donor[1] = static_cast<std::uint32_t>(pu(t[6]));
        c.u = pf(t[7]);
        c.safeFallback = pb(t[8]);
        c.acceptedDirectRecheck = pb(t[9]);
        c.valid = pb(t[10]);
        c.fieldCount = static_cast<unsigned>(pu(t[11]));
        if (c.donorCount < 1 || c.donorCount > 2 || c.fieldCount > 2 || c.donor[0] >= ns || (c.donorCount == 2 && c.donor[1] >= ns))
          bad("opt fields out of range");
      } else if (k == "rej") {
        need(t, 5, "rej");
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("rej index");
        CandidateFrameRecord& f = rec.frames[i];
        bool done = false;
        for (RejectedPair& r : f.rejected)
          if (r.sourceIndex == 0xFFFFFFFFu) {
            r.sourceIndex = static_cast<std::uint32_t>(pu(t[2]));
            r.reason = static_cast<RejectedPair::Reason>(pu(t[3]));
            r.warpOnly = pb(t[4]);
            done = true;
            break;
          }
        if (!done) bad("too many rej lines");
      } else if (k == "ctr") {
        need(t, 3, "ctr");
        bool found = false;
        for (const CtrDef& c : kAnalysisExact) if (t[1] == c.name) { corr.counters.*c.m = pu(t[2]); found = true; ++ctrSeen; }
        if (!found) bad("unknown counter " + t[1]);
      } else if (k == "rctr") {
        need(t, 3, "rctr");
        bool found = false;
        for (const RCtrDef& c : kReconExact) if (t[1] == c.name) { rec.recon.*c.m = pu(t[2]); found = true; ++rctrSeen; }
        if (!found) bad("unknown counter " + t[1]);
      } else {
        bad("unknown MA1E line '" + k + "'");
      }
    } else if (section == 'P') {
      if (k == "exposure") {
        need(t, 8, "exposure");
        ++expSeen;
        const std::size_t j = pu(t[1]);
        if (j >= ns) bad("exposure index");
        ExposureFit& e = corr.sourceExposure[j];
        e.valid = pb(t[2]); e.position = pd(t[3]); e.interval = static_cast<std::uint32_t>(pu(t[4]));
        e.alpha = pd(t[5]); e.score = pd(t[6]); e.candidates = static_cast<std::uint32_t>(pu(t[7]));
      } else if (k == "change") {
        need(t, 4, "change");
        auto& v = t[1] == "target" ? corr.targetChange : corr.sourceChange;
        const std::size_t i = pu(t[2]);
        if (i >= v.size()) bad("change index");
        v[i] = pd(t[3]);
      } else if (k == "pdecision") {
        need(t, 8, "pdecision");
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("pdecision index");
        TargetDecision& d = corr.decisions[i];
        d.matchScore = pd(t[2]); d.matchMargin = pd(t[3]); d.fineError = pd(t[4]);
        d.fineBestError = pd(t[5]); d.safeDonorFineError = pd(t[6]); d.rejectedScore = pd(t[7]);
      } else if (k == "pdonor") {
        need(t, 5, "pdonor");
        const std::size_t i = pu(t[1]), q = pu(t[2]);
        if (i >= nt || q >= corr.decisions[i].donors.size()) bad("pdonor index");
        corr.decisions[i].donors[q].confidence = pd(t[3]);
        corr.decisions[i].donors[q].exposure = pd(t[4]);
      } else if (k == "popt") {
        if (t.size() < 9) bad("popt too short");
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("popt index");
        CandidateFrameRecord& f = rec.frames[i];
        const std::size_t o = pu(t[2]);
        if (o >= f.options.size()) bad("popt order");
        CandidateOption& c = f.options[o];
        c.ladderBase = pd(t[3]); c.ladderScore = pd(t[4]); c.spatialValid = pb(t[5]); c.spatial = pd(t[6]);
        c.lumaDigest = pdig(t[7]);
        const std::size_t fc = pu(t[8]);
        if (fc != c.fieldCount || t.size() != 9 + 4 * fc) bad("popt field groups");
        for (std::size_t q = 0; q < fc; ++q) {
          c.fields[q].sourceIndex = static_cast<std::uint32_t>(pu(t[9 + 4 * q]));
          c.fields[q].digest = pdig(t[10 + 4 * q]);
          c.fields[q].bytes = pu(t[11 + 4 * q]);
          c.fields[q].injected = pb(t[12 + 4 * q]);
        }
      } else if (k == "win") {
        need(t, 6, "win");
        ++winSeen;
        const std::size_t i = pu(t[1]);
        if (i >= nt) bad("win index");
        CandidateFrameRecord& f = rec.frames[i];
        if (t[2] == "-") { f.hasWinnerFile = false; f.provisionalWinner = -1; }
        else {
          f.hasWinnerFile = true;
          f.provisionalWinner = static_cast<int>(pu(t[2]));
          if (static_cast<std::size_t>(f.provisionalWinner) >= f.options.size()) bad("winner order out of range");
          f.winnerRel = t[3];
          f.winnerSha = pdig(t[4]);
          f.winnerBytes = pu(t[5]);
        }
      } else if (k == "pctr") {
        need(t, 3, "pctr");
        for (const CtrDef& c : kAnalysisObserved) if (t[1] == c.name) corr.counters.*c.m = pu(t[2]);
      } else if (k == "prctr") {
        need(t, 3, "prctr");
        if (t[1] == "peakBytes") rec.recon.peakBytes = pu(t[2]);
      } else {
        bad("unknown MA1P line '" + k + "'");
      }
    } else if (section == 'L') {
      need(t, 2, "local line");
      if (k == "manifest_sha256") rec.manifestSha = t[1];
      else if (k == "generation") rec.generation = t[1];
      else if (k == "candidate_token") rec.token = t[1];
      else if (k == "endian") { if (t[1] != "le") bad("unsupported endianness"); }
      else bad("unknown MA1L line '" + k + "'");
    } else {
      bad("line outside a section");
    }
  }
  if (rec.algorithm != kCandidateAlgorithmVersion) bad("algorithm '" + rec.algorithm + "' differs from this build");
  if (!haveRoles || rec.token.empty()) bad("incomplete record");
  if (!haveMetric) bad("record has no metric version (old metric; re-run candidates)");
  if (p1Seen != nt) bad("pass-1 completion lines do not cover every Target frame");
  for (std::size_t i = 0; i < nt; ++i) {
    const CandidateFrameRecord& f = rec.frames[i];
    if (!f.pass1Complete) bad("pass 1 is incomplete for frame " + std::to_string(i));
    if ((p1Has[i] == 1) != f.hasWinnerFile) bad("winner-present state disagrees with the winner line for frame " + std::to_string(i));
    if (f.hasWinnerFile && f.options[static_cast<std::size_t>(f.provisionalWinner)].lumaDigest != f.winnerSha)
      bad("winner plane digest differs from the winning option's luma digest for frame " + std::to_string(i));
  }
  if (ctrSeen != sizeof(kAnalysisExact) / sizeof(kAnalysisExact[0]) || rctrSeen != sizeof(kReconExact) / sizeof(kReconExact[0]))
    bad("missing counters");
  if (corr.shotCorrespondence.size() != corr.targetShots.size()) bad("shot correspondence count");
  if (decSeen != nt || foSeen != nt || winSeen != nt || expSeen != ns) bad("per-frame line counts do not match the role frame counts");
  corr.status = CorrespondenceResult::Status::Ok;
  for (std::size_t i = 0; i < nt; ++i)
    for (const CandidateOption& o : rec.frames[i].options)
      if (o.order == 0xFFFFFFFFu) bad("option table incomplete");
  return rec;
}

// ---- residual record + table --------------------------------------------------------------------------------------

struct ResidualRecordWriter::Impl {
  Out out;
  Impl(const fs::path& f) : out(f) {}
};

ResidualRecordWriter::ResidualRecordWriter(const fs::path& outFile, const CandidateRecord& cand) : impl_(new Impl(outFile)) {
  impl_->out.put(std::string(kResidualRecordMagic) + "\n@E\n");
  impl_->out.put("algorithm " + std::string(kCandidateAlgorithmVersion) + "\n");
  impl_->out.put(std::string("metric ") + kMetricVersion + "\n");
  impl_->out.put("config " + toHex(cand.configId) + "\n");
  impl_->out.put("candidate_record_sha256 " + toHex(cand.recordSha) + "\n");
  impl_->out.put("target_sequence_sha256 " + toHex(cand.roles[0].sequence) + "\n");
  impl_->out.put("source_sequence_sha256 " + toHex(cand.roles[1].sequence) + "\n");
  impl_->out.put("frames " + num(cand.roles[0].frameNumbers.size()) + "\n");
  impl_->out.put("@P\n");
}
ResidualRecordWriter::~ResidualRecordWriter() { delete impl_; }

void ResidualRecordWriter::addFrame(std::size_t index, const std::vector<ResidualOptionRow>& rows) {
  for (const ResidualOptionRow& r : rows)
    impl_->out.put("res " + num(index) + " " + num(r.order) + " " + flag(r.winner) + " " + flag(r.spatialValid) + " " + num(r.spatial) +
                   " " + num(static_cast<unsigned>(r.prevState)) + " " + (r.prevState == EdgeState::Measured ? num(r.prev) : std::string("-")) +
                   " " + num(static_cast<unsigned>(r.nextState)) + " " + (r.nextState == EdgeState::Measured ? num(r.next) : std::string("-")) +
                   " " + num(static_cast<unsigned>(r.mStatus)) + " " + (r.mStatus == TemporalReduction::Status::Valid ? num(r.m) : std::string("-")) + "\n");
}
Digest ResidualRecordWriter::finish() {
  impl_->out.put("@L\nendian le\n");
  const Digest d = impl_->out.hash();
  impl_->out.put("@END " + toHex(d) + "\n");
  impl_->out.close();
  return d;
}

struct ProvisionalTableWriter::Impl {
  Out out;
  std::uint64_t rows = 0;
  TemporalStatusCounts counts;
  Impl(const fs::path& f) : out(f) {}
};

ProvisionalTableWriter::ProvisionalTableWriter(const fs::path& outFile, const CandidateRecord& cand) : impl_(new Impl(outFile)) {
  Out& o = impl_->out;
  o.put("# schema,shiftloom.motion_alignment.provisional_residuals,2\n");
  o.put(std::string("# algorithm,") + kCandidateAlgorithmVersion + "\n");
  o.put("# opencv," + cand.opencv + "\n");
  o.put("# config_sha256," + toHex(cand.configId) + "\n");
  o.put("# candidate_record_sha256," + toHex(cand.recordSha) + "\n");
  o.put("# target_sequence_sha256," + toHex(cand.roles[0].sequence) + "\n");
  o.put("# source_sequence_sha256," + toHex(cand.roles[1].sequence) + "\n");
  o.put("# target_frames," + num(cand.roles[0].frameNumbers.size()) + "\n");
  o.put("# source_frames," + num(cand.roles[1].frameNumbers.size()) + "\n");
  o.put("# population,provisional_winner_only,one_row_per_target_frame_with_a_winner\n");
  o.put("# missing_value,NA\n");
  o.put(std::string("# metric,") + kMetricVersion + "\n");
  o.put("# temporal_status,both|prev_only|next_only|not_applicable\n");
  o.put("# temporal_m,mean_of_two_edge_means|sole_edge|NA_not_applicable\n");
  o.put("target_index,target_frame,shot_index,shot_length,option_order,option_kind,donor_a,donor_b,u,safe_fallback,accepted_direct,fallback_donor,prior_match_donor,spatial,temporal_prev,temporal_next,temporal_m,temporal_status\n");
}
ProvisionalTableWriter::~ProvisionalTableWriter() { delete impl_; }
std::uint64_t ProvisionalTableWriter::rows() const { return impl_->rows; }
TemporalStatusCounts ProvisionalTableWriter::statusCounts() const { return impl_->counts; }

void ProvisionalTableWriter::addWinner(std::size_t index, std::int64_t targetFrame, std::uint32_t shotIndex,
                                       std::uint32_t shotLength, const CandidateOption& c, const ResidualOptionRow& r,
                                       bool fallbackDonor, bool priorMatchDonor) {
  if (!r.spatialValid || !std::isfinite(r.spatial)) throw std::runtime_error("table: non-finite winner spatial residual");
  if (r.mStatus == TemporalReduction::Status::Invalid || (r.mStatus == TemporalReduction::Status::Valid && !std::isfinite(r.m)))
    throw std::runtime_error("table: winner has a missing, stale or non-finite required temporal measurement (no calibration-ready table)");
  const bool prevOk = r.prevState == EdgeState::Measured, nextOk = r.nextState == EdgeState::Measured;
  if (r.mStatus == TemporalReduction::Status::Valid && !prevOk && !nextOk) throw std::runtime_error("table: temporal M without a measured edge");
  const char* kind = c.kind == OptionKind::Direct ? "direct" : (c.kind == OptionKind::SingleWarp ? "single_warp" : "double_warp");
  const char* ts = r.mStatus == TemporalReduction::Status::NotApplicable ? "not_applicable"
                   : (prevOk && nextOk) ? "both" : (prevOk ? "prev_only" : "next_only");
  const bool dbl = c.kind == OptionKind::DoubleWarp;
  std::string line = num(index) + "," + num(targetFrame) + "," + num(shotIndex) + "," + num(shotLength) + "," + num(c.order) + "," + kind +
                     "," + num(c.donor[0]) + "," + (dbl ? num(c.donor[1]) : std::string("NA")) + "," + (dbl ? num(c.u) : std::string("NA")) +
                     "," + flag(c.safeFallback) + "," + flag(c.acceptedDirectRecheck) + "," + flag(fallbackDonor) + "," + flag(priorMatchDonor) + "," + num(r.spatial) + "," +
                     (prevOk ? num(r.prev) : std::string("NA")) + "," + (nextOk ? num(r.next) : std::string("NA")) + "," +
                     (r.mStatus == TemporalReduction::Status::Valid ? num(r.m) : std::string("NA")) + "," + ts + "\n";
  impl_->out.put(line);
  ++impl_->rows;
  if (r.mStatus == TemporalReduction::Status::NotApplicable) ++impl_->counts.notApplicable;
  else if (prevOk && nextOk) ++impl_->counts.both;
  else if (prevOk) ++impl_->counts.prevOnly;
  else ++impl_->counts.nextOnly;
}

Digest ProvisionalTableWriter::finish(const Digest& residualRecordSha) {
  const TemporalStatusCounts& c = impl_->counts;
  if (c.sum() != impl_->rows) throw std::runtime_error("table: temporal_status counts do not sum to the winner rows (no calibration-ready table)");
  // Covered by the table digest: counts line; the trailer repeats it so a reader can compare both against the rows.
  const std::string counts = "both," + num(c.both) + ",prev_only," + num(c.prevOnly) + ",next_only," + num(c.nextOnly) +
                             ",not_applicable," + num(c.notApplicable);
  impl_->out.put("# temporal_status_counts," + counts + "\n");
  const Digest d = impl_->out.hash();  // every byte before the trailer (rows + counts line)
  impl_->out.put("# end,rows," + num(impl_->rows) + "," + counts + ",residual_record_sha256," + toHex(residualRecordSha) + ",table_sha256," + toHex(d) + "\n");
  impl_->out.close();
  return d;
}

}  // namespace shiftloom::ma
