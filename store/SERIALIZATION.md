# Result store serialization and adapter handoff (T12, manifest version 1)

All integers little-endian, fixed width. `str` = u32 byte count + UTF-8 bytes. `list(x)` = u32 count + items.
`rat` = i64 num, i64 den. `digest` = 32 raw SHA-256 bytes.

## Disk layout

`<root>/<instance-uid>/.staging-<generation-uuid>/<payload>` while a job runs, renamed to
`<root>/<instance-uid>/<generation-uuid>/` on publication. Both ids are fresh random UUIDv4 per attempt (S-4).
Published generations are never modified or deleted. A failed attempt may leave an empty `<instance-uid>` folder.
Scratch: `<OS temp>/shiftloom-job-<generation-uuid>`, removed when the job object is destroyed.
A killed process can leave its own staging/scratch folder; nothing sweeps them.

## Project parameter

`"SLRS:"` + lowercase hex of:

| field | encoding |
| --- | --- |
| magic | `SLRM` |
| version | u32 = 1 (larger: refused "made by a newer plug-in") |
| kind | u8: 1 Frame Repair, 2 Motion Align |
| instance uid, generation uuid | str, str (relative path = `uid/uuid`) |
| results root at write time | str, absolute |
| render scale | 4 x i64 = 1,1,1,1 |
| settings | canonical settings (below) |
| edits | canonical edits (below) |
| mask connected | u8 |
| inputs | list(u8 role: 1 Source, 2 Target, 3 Mask; i64 frame; str view; digest) |
| files | list(str name; u64 size; digest) |
| outputs | list(i64 frame; str view; u8 state: 1 Resolved, 2 Unresolved; list(u32 input index); list(u32 file index); list(u8) recipe) |
| checksum | digest of all preceding bytes |

Canonical settings: list(str name; str value), sorted by name then value, names unique. `settingsRevision()` is the
SHA-256 of these bytes.

Canonical edits: list(rat marker start), str frames, list(i64 target; i64 source), u8 hold enabled,
i64 hold frame (0 when disabled). Marker order and values are kept exactly as supplied; marker comments, durations
and flags have no field.

## Input digests

Source and Target: `shiftloom::ma::FrameIdentity` (MA1E v2), unchanged: full format raster, RGBA32F LE, rows
bottom-to-top, outside bbox hashed as +0, RGB omits alpha.

Match mask: SHA-256 of record `MA1K` (not MA1E compatible):
`"MA1K"`, u32 1, str `mask`, i64 frame, rangeFirst, rangeLast, rat time, timeOrigin, fps, par, str view,
2 x rat proxy (1/1), 4 x i64 format, 4 x i64 bbox (full reported), u8 representation = 1 (float32 alpha),
u64 pixels, u64 bytes (= 4 x pixels), then the full-format alpha raster (same order as images, outside bbox +0).
Disconnected mask: `mask connected = 0` and no mask inputs.

## Adapter contract (T16-T19)

Publish: construct `PublishJob(kind, defaultResultsRoot())`; `recordInput` every image the job evaluates;
`addPayload` every saved picture/sample; build a `Snapshot` (settings, edits, mask state, outputs); call
`publish`. Any exception or destroying the job keeps the previous manifest. Host undo group and the parameter write
belong inside `switchManifest`.

* FR outputs: one per requested (frame, view). Resolved ones require `Source(frame)` and both donors.
  Not-repairable ones are `Unresolved` and render as passthrough.
* MA outputs: one per (Target frame, view), requiring `Target(frame)`, every donor Source frame and, with a mask,
  the mask frame(s) used. MA render verifies these for Unresolved records too.
* At least one output must be `Resolved`, otherwise publication is refused.

Structural enforcement (publication and restore both refuse otherwise): a resolved FR record must require its own
`Source(frame)`, at least two distinct donor Source frames of the same view and at least one saved payload; a
resolved MA record must require its own `Target(frame)` and at least one donor Source; with a mask connected, MA
records must require their mask. Required inputs always share the output view, FR accepts only Source inputs,
required keys are never duplicated, and (frame, view) outputs are unique. Unresolved FR records stay legitimate
passthrough without donors or payload. Payload names additionally refuse Windows reserved device basenames
(CON, PRN, AUX, NUL, CONOUT$, CONIN$, COM0–COM9, LPT0–LPT9), case-insensitive, with or without extension.

Render: `parseManifest` the parameter (on `StoreError` report `renderFailureText(kind, frame, e.reason())`, using
`Reason::DamagedRecord` when the reason is None), then `verifyForRender`. It reads only the record's `required`
inputs; `Manifest::find` gives that list in advance for host pre-checkout. It never takes live settings or edits.

Behaviour choices for review:
* MA: a mask connected or disconnected since Analyse fails as `mask changed`.
* MA: a Target (frame, view) with no record fails as `Target changed`.
* FR: a frame requested for another view only fails as `missing file`.

Status: `pendingChanges(active, currentSettings, currentEdits)`; the adapter words the line.
The store is not thread-safe per `PublishJob`; `Manifest`, `verifyForRender` are safe to call concurrently on a
const manifest.

## Timing key (v2 analysis records, plan R4 C4 / corrections D5)

`Analysis::timingKeySha256` (record v2) is the SHA-256, 64 lowercase hex, of a canonical text built by
`engine/perf/Reuse.cpp` `timingKey`. `engine::perf::analyse` fills it for every v2 record from `Request::timingKeyInputs`.
Text: lines `name=value\n`, first line `key=slma-timing-key-1`. Doubles are 16-hex bit patterns (-0 = +0); host strings are
`<byte length>:<bytes>`. Lines, in order: `mode` (effective mode), `explicit` (analysisExplicit), `maskInput` (matchMask),
`maskChannel` (Custom Mask only), `maskBound`/`maskLayer`/`maskStage`, `maskRows` count and one `m=` per row
(`1:<plane sha>` or `0`), `legacyMask`, `targetDigests`, `donorDigests`, `targetStart`, `targetRows`, `targetRate`,
`sourceRate`, `donorFrames`, `donorNative`, `targetFormat`, `sourceFormat`, `canvas` (size, par, tick, origin) and the four
placement vectors (`canvasTarget/Source/Mask/SourceNominal`, each placement = matrix + clip polygon), `colour`, `view`,
`detectCuts`, `pins` (sorted, de-duplicated; every mode, since manual matches steer all timing), and, when
followPerformance: `hold`, `priority`, and for Face/Lips with
fractional sampling `rustGroup` (`cuda` for CUDA and FFmpeg, `cpu` for CPU); then `pose` (People: pose model SHA-256),
`timingRevision`. Excluded: backend identity, slots, proofs, the sampling choice. Changing the text format needs a new
header version.

Host contract (T13d/T14c): on every Analyse fill `Request::timingKeyInputs` (`TimingKeyInputs`, Reuse.h) with
`targetRowDigests` (one per Target row), `donorDigests` (one per donor table entry), `colourIdentity`, `view` (Nuke; empty
on AE) and, for a Nuke legacy mask (matchMask with analysisExplicit false), `legacyMaskDigests` (one per Target row,
empty text = absent). To test reuse, build the current key with `timingKey(current, inputs)` where `current` is a copy of
the saved record whose settings, canvas, targetStart/rates/formats/donor table, maskBinding/maskRows and poseModelSha256
hold the freshly reread values and whose `settings.performance.sampling` is the requested engine; then call
`canReuseTiming(saved, key, requestedSampling, nukeHost)` and `restage(...)`. `restage` takes the saved timing
(`rebuildResolved`) and re-runs only `stageSamples` with the new backend.
