// Timing reuse across engines (plan R4 C4, corrections D5). Bodies in Reuse.cpp (T12).
#pragma once

#include <string>
#include <vector>

#include "engine/perf/Analysis.h"
#include "engine/perf/Sampling.h"

namespace shiftloom::ma::perf {

// Host-recorded inputs of the canonical key that the Analysis itself does not carry. The host fills every field from
// its freshly reread inputs on each Analyse (the same values at solve time and at reuse time); an empty string or
// vector is a valid value ("none") and is part of the key. Vectors that are not empty must have one entry per Target
// row (targetRowDigests, legacyMaskDigests) or per donor table entry (donorDigests). Entries are opaque text of any
// bytes; they are length-prefixed in the key.
struct TimingKeyInputs {
  std::vector<std::string> targetRowDigests;   // AE recorded native digests / Nuke per-row graph hash + frame digest
  std::vector<std::string> donorDigests;       // the same for the Source donor table
  std::string colourIdentity;                  // Nuke _color.identity / AE project depth and working space
  std::string view;                            // Nuke view, empty on AE
  // The effective legacy mask (D3 a/b): a Nuke derived Face/Lips or derived Custom Mask whose input 2 is connected
  // (settings.matchMask) while analysisExplicit is false. One post-channel digest per Target row (empty text = absent).
  // Explicit Custom Mask uses Analysis::maskBinding/maskRows instead; leave this empty then.
  std::vector<std::string> legacyMaskDigests;
};

// SHA-256 (64 lowercase hex) over the canonical text of C4: effective mode (+ analysisExplicit, matchMask), maskChannel
// (Custom Mask), mask binding and per-row mask digests with the present flag, input digests, target start/row
// count/tick rate, source rate and donor table, formats, the full canvas, colour identity, view, detectCuts, normalized
// pins and hold (Follow Performance), priority, pose model SHA-256 (People), timingRevision and the Face/Lips Rust
// timing group (derived from settings.performance.sampling: "cuda" for CUDA and FFmpeg, "cpu" for CPU). Backend
// identity, slots, proofs and the sampling choice itself are excluded. Only the fields named here of `analysis` are read,
// so a host may build the *current* key from a copy of the saved record whose key-relevant fields (settings, canvas,
// targetStart/rates/formats/donor table, maskBinding/maskRows, poseModelSha256) hold the freshly reread values.
std::string timingKey(const Analysis& analysis, const TimingKeyInputs& inputs);

// True only for a sampled saved v2 record whose stored timingKeySha256 equals `currentKey` and whose old engine
// (saved.samples.backend) and requested engine lie in one reuse group: Fast modes (General/People/Custom Mask) all
// fractional engines; Face/Lips on AE {CUDA, FFmpeg} and {CPU}; Face/Lips on Nuke never (D5: fresh solve).
// Whole/Automatic/Warp requests and records are never reusable.
bool canReuseTiming(const Analysis& saved, const std::string& currentKey, Sampling requested, bool nukeHost);

// The canonical per-row timing of a saved record (Sampling.h:66-82): Direct -> a = index; Between -> slot lo/hi and
// fraction; Hold keeps the saved active-row index in `a` and the row's own phase/reason/protect/constrained, so the
// re-encoded row is identical. Throws a named refusal when the record is not a sampled v2 record or is inconsistent.
std::vector<ResolvedSample> rebuildResolved(const Analysis& saved);

// Restages the saved timing with a new backend from native full-quality donors; never solves. `inputs.coverage` must hold
// the donor table of the saved record (frames, and native when saved); the other Inputs fields are not read. The saved
// veto is used. Throws like stageSamples.
SamplesData restage(const Inputs& inputs, const Analysis& saved, RifeBackend backend, const RifeFactory& factory,
                    FrameReader& reader, InputIdentity& identity, SlotStore& store, const CancelFn& cancelled,
                    const std::function<void(float)>& progress);

}  // namespace shiftloom::ma::perf
