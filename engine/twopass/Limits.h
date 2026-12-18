// Limits.h: every constant of the MA2 two-pass method (plan r4 section 1, decisions D2-D13, Appendix A-D), each defined once.
// Each value names the script file and line it comes from (folder ma2-precision-test/results-ref/scripts), or "plan" if no script has it.
#pragma once

#include <algorithm>
#include <cmath>

namespace shiftloom::ma::twopass::limits {

// Types follow the script: float = float32 arithmetic on arrays (compare with the same operator), double = Python float arithmetic.
// Pixel limits marked /1080 are scaled with pixelScale1080(H).

// ---- Frames (M1) -----------------------------------------------------------------------------------------------------
// Luma for the first-pass gradient (float32 in the script).
// prep_rg.py:19
inline constexpr float kLumaWeightR = 0.2126f;
// prep_rg.py:19
inline constexpr float kLumaWeightG = 0.7152f;
// prep_rg.py:19
inline constexpr float kLumaWeightB = 0.0722f;
// Gradient blur sigma (OpenCV parameter, double).
// prep_rg.py:22
inline constexpr double kGradBlurSigma = 1.0;
// Sobel aperture of the gradient. prep_rg.py:23; also n10_verify.py:516 (grad_xy), refine.py:8 uses 5 (see Fine-tune).
inline constexpr int kSobelKsize = 3;
// Gradient magnitude divisor. prep_rg.py:24
inline constexpr float kGradDivisor = 4.0f;
// Plate freeze: side of the box mean of the per-pixel max-channel difference to the previous frame. frz_all.py:6
inline constexpr int kFrozenBoxSize = 25;
// Plate frame is a frozen copy when that box mean is below this (only the copy; the first frame of a freeze is real). frz_all.py:8
inline constexpr double kFrozenThreshold = 6.0;
// AI duplicate: pair statistic (99th percentile of 16x16 block means of luma difference) below this = file repeats the one before.
// r3lib.py:3 (FREEZE_THR), used by ai_roots at r3lib.py:37 for AI frames.
inline constexpr double kAiDuplicateThreshold = 2.0;
// AI duplicate, second part: 25x25 box maximum of the M1 freeze statistic below this. plan M1 (no script line; see report).
inline constexpr double kAiDuplicateBoxMax = 50.0;
// Block size of the duplicate statistic. r3lib.py:5 (BLK)
inline constexpr int kBlockSize = 16;
// Percentile of the block means. r3lib.py:14
inline constexpr int kBlockPercentile = 99;
// Raw-plate AI test at 96x54 (INTER_AREA); files with mean difference below kRawPlateRatio x median are never candidates. raw_all.py:3
inline constexpr int kRawPlateWidth = 96;
// raw_all.py:3
inline constexpr int kRawPlateHeight = 54;
// raw_all.py:3
inline constexpr double kRawPlateRatio = 0.35;
// Validity of a placed AI pixel: warp of a plane of kValidPlane must reach kValidMin. prep_rg.py:139; ma2lib.py:56
inline constexpr int kValidPlane = 255;
// prep_rg.py:139; ma2lib.py:56
inline constexpr int kValidMin = 250;
// AE pixel centre offset in the placement matrix: px - s*ax + 0.5*(s-1). ma2lib.py:45
inline constexpr double kAeCentreOffset = 0.5;
// Rate guard: file = floor(F * ai_fps / 25 + 1e-9); count = ceil(n * 25 / ai_fps - 1e-9). ma2lib.py:62; n1lib.py:129; prep_rg.py:137
inline constexpr double kRateGuard = 1e-9;
// Frame decode (ma2lib.py:33, comment only): ffmpeg scale in_color_matrix=bt709, in_range=tv, out_range=pc, bicubic, rgb24.
// Scripts take the plate from the host as linear float in the plug-in (plan T0.2); not a constant here.

// ---- First pass (M2) -------------------------------------------------------------------------------------------------
// Motion region: Gaussian sigma on the max-channel difference of t-1 and t+1. prep_rg.py:43
inline constexpr double kMotionBlurSigma = 2.0;
// Motion region: threshold on the blurred difference (float32 compare, strictly above). prep_rg.py:44
inline constexpr float kMotionThreshold = 12.0f;
// Motion region dilation: ellipse of diameter 2*int(kMotionDilateFracH*H)+1. prep_rg.py:45 (see motionDilateSize)
inline constexpr double kMotionDilateFracH = 0.04;
// Motion region under this many pixels = the whole valid frame. prep_rg.py:50 and :77
inline constexpr int kMotionMinPixels = 500;
// Neighbour frames for the motion region: t-1 clamped to 0, t+1 clamped to the last plate frame. prep_rg.py:42
inline constexpr int kMotionNeighbour = 1;
// Dense candidate window: AI file slots p = t+s, s in [-kSlotRange, kSlotRange]. prep_rg.py:9 (SHIFT_RANGE)
inline constexpr int kSlotRange = 10;
// Candidate window of the walk: the five slots p0-2 ... p0+2. walk_rg.py:59; walk3_rg.py:33-35
inline constexpr int kWindowHalf = 2;
// Keep tolerance: keep if c0 <= (1+kKappa)*best + kEps (and level ok). walk_rg.py:10 (PARAMS kappa), walk_rg.py:78
inline constexpr double kKappa = 0.10;
// Confident slip: best/second ratio <= kRho. walk_rg.py:11 (PARAMS rho), walk_rg.py:85
inline constexpr double kRho = 0.85;
// Recent matched frames that define the level of the shot. walk_rg.py:12 (PARAMS level_n)
inline constexpr int kLevelWindow = 25;
// Level threshold = max(kLevelFloor*median, median + kLevelMadSigmas*kMadScale*MAD). walk_rg.py:13, :33
inline constexpr double kLevelFloor = 1.3;
// Fewer matched frames than this: level threshold = kLevelFewFactor*median. walk_rg.py:33
inline constexpr int kLevelFewCount = 8;
// walk_rg.py:33 (2.0*med while n < 8)
inline constexpr double kLevelFewFactor = 2.0;
// Consistency constant of the median absolute deviation. walk_rg.py:33 (1.4826)
inline constexpr double kMadScale = 1.4826;
// walk_rg.py:33 (3*1.4826*MAD)
inline constexpr double kLevelMadSigmas = 3.0;
// Absolute guard (gradient units) against zero-cost ties. walk_rg.py:23 (PARAMS eps), walk3_rg.py:49
inline constexpr double kEps = 0.02;
// Guard in the cost ratio of the best and second candidate. walk_rg.py:72 (1e-9); walk3_rg.py:39
inline constexpr double kRatioGuard = 1e-9;
// Margin of the MOVE rule = kMarginMult x median relative second difference. walk3_rg.py:8 (MARGIN_MULT)
inline constexpr double kMarginMult = 2.0;
// Fewer triples than this: the margin is taken on shift 0 instead. walk3_rg.py:105
inline constexpr int kMarginMinTriples = 8;
// Guard in the relative second difference max(c1, 1e-6). walk3_rg.py:102
inline constexpr double kMarginGuard = 1e-6;

// ---- Person area (M2b) -----------------------------------------------------------------------------------------------
// Person area is used when a body is found on at least this share of the real plate rows. plan M2b (no script line).
inline constexpr double kBodyVisibleShare = 0.90;
// A kept person's box is grown by kPersonBoxGrow x its height. person_area.py:18
inline constexpr double kPersonBoxGrow = 0.5;
// Keypoint score test "> 3" (scores are 5 for a visible point, 0 otherwise, mp_track.py:15). person_area.py:16; mp_line.py:15;
// mp_follow.py:23; mp_witness3.py:28. Not named in the plan; same value as the visibility test (plan M7.1).
inline constexpr double kPointScoreMin = 3.0;

// ---- Check of certain frames, Part A (M3) ----------------------------------------------------------------------------
// Tile side, small = round(kSmallTileFracH*H) | 1. n10_verify.py:158 (limits.json:5)
inline constexpr double kSmallTileFracH = 0.045;
// Tile side, large = round(kLargeTileFracH*H) | 1. n10_verify.py:159 (limits.json:6)
inline constexpr double kLargeTileFracH = 0.090;
// Grid stride in pixels. n10_verify.py:160 (limits.json:7)
inline constexpr int kTileStridePx = 24;
// Correlation search radius N = round(kOcSearchFracH*H). n10_verify.py:161 (limits.json:26, part_b.oc_nf; part_a.shared_oc_nf is the same value and is never read)
inline constexpr double kOcSearchFracH = 0.020;
// Grid margin = max(w_small/2 + N + kTileMarginExtra, w_large/2 + kTileMarginLargeExtra). n10_verify.py:162
inline constexpr int kTileMarginExtra = 3;
// n10_verify.py:162
inline constexpr int kTileMarginLargeExtra = 2;
// Blur kernel of the change test (plain luma, Gaussian kernel k x k, sigma 0). n10_verify.py:236 (limits.json:12)
inline constexpr int kChangeBlurKsize = 5;
// Change threshold = max(kChangeFloor, median + kChangeMadMult*kChangeMadScale*MAD). n10_verify.py:241-242 (limits.json:13-15)
inline constexpr double kChangeMadScale = 1.0;
// n10_verify.py:242 (limits.json:13)
inline constexpr double kChangeMadMult = 4.0;
// n10_verify.py:242 (limits.json:15, diff_floor_u8)
inline constexpr double kChangeFloor = 4.0;
// Changed pixels within kChangedWithinWindows x w_small of the shared area count. n10_verify.py:277 (limits.json:16)
inline constexpr double kChangedWithinWindows = 2.0;
// Shared area dilation: kernel diameter = max(1, round(kDilateWindows*w_small) | 1). n10_verify.py:278 (limits.json:17)
inline constexpr double kDilateWindows = 1.0;
// Distance transform mask size (CV_DIST_L2, 5). n10_verify.py:309 (not in the plan)
inline constexpr int kDistanceMaskSize = 5;
// A moving tile needs at least this changed share of its pixels. n10_verify.py:280, :343 (limits.json:19)
inline constexpr double kTimingMinChangedFrac = 0.10;
// A moving tile needs a median flow of at least this many pixels. n10_verify.py:281, :350 (limits.json:21)
inline constexpr double kTimingMinFlowPx = 1.0;
// Target flow of a row: incoming and outgoing flow agree when their dot product is above kFlowAgreeMinDot and the shorter is
// at least kFlowAgreeRatio of the longer; then the mean (factor kFlowMeanFactor) is used, else the longer one. n10_verify.py:251-255
// (plan Appendix D7)
inline constexpr double kFlowAgreeMinDot = 0.0;
// n10_verify.py:252
inline constexpr double kFlowAgreeRatio = 0.5;
// n10_verify.py:254-255
inline constexpr double kFlowMeanFactor = 0.5;
// DIS optical flow preset: MEDIUM (cv2.DISOPTICAL_FLOW_PRESET_MEDIUM). n10_verify.py:172, :714 (limits.json:20, part_a.dis_preset)
// Comment only: a preset name, not a number.

// ---- Correlation, Part B and r10gpu (plan D2) ------------------------------------------------------------------------
// Fine window correlation: Gaussian sigma of the small window (0.045*H) and the large window (0.090*H). n10_verify.py:212 (shared pass,
// limits.json:8) and n10_verify.py:445 (limits.json:25, part_b.oc_sigma[0])
inline constexpr double kOcSigmaSmall = 1.2;
// n10_verify.py:446 (limits.json:25, part_b.oc_sigma[1])
inline constexpr double kOcSigmaLarge = 2.0;
// Gaussian kernel size per sigma: int(round(sigma*kOcKernelScale + 1)) | 1. r10gpu.py:9 (sig*4*2+1)
inline constexpr double kOcKernelScale = 8.0;
// Minimum correlation for a usable window (float32 compare). n10_verify.py:213 (limits.json:10, shared_cmin) and n10_verify.py:442
// (limits.json:27, cmin_fine)
inline constexpr float kOcMinCorr = 0.50f;
// Largest sub-pixel shift of a shared-area tile, in pixels, NOT scaled by H/1080 in the script. n10_verify.py:214 (limits.json:11);
// used with the edge flag == 0 at n10_verify.py:229
inline constexpr float kOcSharedMaxShift = 3.0f;
// Sobel divisor of the correlation gradient (float32). r10gpu.py:15; n10_verify.py:516-517
inline constexpr float kOcSobelScale = 8.0f;
// Epsilon of the gradient weight m/(m+EPS) (float32). r10gpu.py:5 (EPS), r10gpu.py:22
inline constexpr float kOcEps = 3.0f;
// Guard on the squared magnitude before inversion. r10gpu.py:22 (1e-12)
inline constexpr double kOcInverseGuard = 1e-12;
// Padding of the windows before the gradient and the correlation crop. r10gpu.py:5 (PAD)
inline constexpr int kOcPad = 3;
// Gate on normalised texture nrg = sum of squared gradients / w^2 (float32). r10gpu.py:43
inline constexpr float kOcNrgGate = 0.02f;
// Mask of strong gradient: squared magnitude above this (float32). r10gpu.py:44
inline constexpr float kOcMaskThreshold = 0.0625f;
// Max-pool of the mask: square kernel of this side. r10gpu.py:44
inline constexpr int kOcMaskPool = 5;
// Regulariser of the normalisation: na + 0.05*nt (float32). r10gpu.py:48
inline constexpr float kOcRegulariser = 0.05f;
// Sub-pixel parabola: factor 0.5, clamp to +-0.5, guard 1e-9 on the second difference. r10gpu.py:52
inline constexpr double kOcParabolaFactor = 0.5;
// r10gpu.py:52
inline constexpr double kOcParabolaClamp = 0.5;
// r10gpu.py:52 (1e-9 guard on d)
inline constexpr double kOcParabolaGuard = 1e-9;
// Peak exclusion radius rr = max(kOcPeakMinRadius, int(kOcPeakFrac*w)). r10gpu.py:56. Computed for the ratio column, which
// n10_verify.py never reads; kept because Appendix A names it. The 1e-3 ratio gate (r10gpu.py:58) is not ported (unused).
inline constexpr int kOcPeakMinRadius = 3;
// r10gpu.py:56
inline constexpr double kOcPeakFrac = 0.08;
// No coarse correlation level: Part B runs the fine window only. limits.json:28 (part_b.use_coarse = false); n10_verify.py:440 (docstring).
// The script never reads the key; the value is kept because Appendix A names it.
inline constexpr bool kOcUseCoarse = false;

// ---- Check of certain frames, Part C (per-tile test, M3) -------------------------------------------------------------
// Localisation allowance, px at 1080 p (scaled with pixelScale1080). n10_verify.py:799 (limits.json:31)
inline constexpr double kLocAllowancePx1080 = 3.0;
// Timing allowance as a share of the local motion. n10_verify.py:800 (limits.json:32)
inline constexpr double kTimingAllowanceFrac = 0.25;
// Absolute ceiling, minimum px at 1080 p (scaled). n10_verify.py:801 (limits.json:33)
inline constexpr double kAbsCeilPx1080 = 6.0;
// Absolute ceiling as a share of the local motion. n10_verify.py:802 (limits.json:34)
inline constexpr double kAbsCeilFrac = 0.50;
// Guard on the local motion length before division. n10_verify.py:820-821
inline constexpr double kMotionGuard = 1e-6;
// Silence: a candidate fails when its usable share is below this (strict). n10_verify.py:803, :907 (limits.json:35)
inline constexpr double kMinUsableFrac = 0.50;
// Lag: fails when the median |along|/motion is above this AND the median |along| is above kLagMaxPx1080 px. n10_verify.py:804, :915
// (limits.json:36)
inline constexpr double kLagMaxFrac = 0.30;
// n10_verify.py:805, :916 (limits.json:37), scaled by H/1080
inline constexpr double kLagMaxPx1080 = 2.0;

// ---- Neighbour warp check, Part E (M4) -------------------------------------------------------------------------------
// Largest gap of real rows for which Part E runs. n10_verify.py:985 (limits.json:53)
inline constexpr int kPartEMaxGap = 4;
// Gradient blur sigma of the warp check. n10_verify.py:986 (limits.json:56)
inline constexpr double kPartEGradSigma = 1.0;
// Candidate passes when its side score <= kPartERefMult x side reference. n10_verify.py:987, :1162 (limits.json:57)
inline constexpr double kPartERefMult = 1.5;
// A side whose reference is more than this times the other side's is broken and skipped. n10_verify.py:988, :1102 (limits.json:59)
inline constexpr double kPartEBrokenRatio = 2.0;
// A single usable side is used alone. n10_verify.py:1094-1110 (limits.json:60, allow_single_side). Side mode is "better side,
// separate" (limits.json:58): the candidate passes when either side passes (n10_verify.py:1162).
inline constexpr bool kPartEAllowSingleSide = true;
// Forward-backward check: base px and flow share. n10_verify.py:547 (limits.json:54, 55)
inline constexpr float kPartEFbBasePx = 1.5f;
// n10_verify.py:547
inline constexpr float kPartEFbFlowFrac = 0.05f;
// Border value of the backward flow remap (out of bounds = failed check). n10_verify.py:541-542
inline constexpr double kPartEBorderValue = 1e4;
// Guard on the reference value before the ratio: max(ref, 1e-6). n10_verify.py:1151, :1157
inline constexpr double kPartEGuard = 1e-6;

// ---- Block rule (M3, Appendix B) -------------------------------------------------------------------------------------
// Opening of the bad-tile mask with a square kBlockOpenSize x kBlockOpenSize kernel, then the largest 8-connected area.
// p2_apply.py:4-7 (thick, n=5)
inline constexpr int kBlockOpenSize = 5;
// p2_apply.py:6 (connectivity=8)
inline constexpr int kBlockConnectivity = 8;
// Share of moving tiles that are solid bad: above this = INTERPOLATE (uncertain). p2_apply.py:18; p2_stage.py:9; p3_final.py:7
inline constexpr double kBlockCut = 0.20;

// ---- Candidates (M4) -------------------------------------------------------------------------------------------------
// With only one certain neighbour: this many AI pictures counted from it towards the open side. n10_verify.py:142 and :145
inline constexpr int kOpenSidePictures = 3;

// ---- Final decision (M5) ---------------------------------------------------------------------------------------------
// Lag of a candidate without timing windows. p3_final.py:31
inline constexpr double kNoTimingLag = 1e9;
// Edge difference of a (row, file) pair with no first-pass cost (used by the no-repeat tie). p3_final.py:18
inline constexpr double kNoEdgeValue = 1e9;
// Median lag is compared rounded to this many pixels (cand_details writes :.2f). n10_verify.py:1300
inline constexpr double kLagRoundingPx = 0.01;
// limits.json:63 ("rank_passing_by median_along_px_then_part_e_ratio") is NOT used: p3_final.py:33 ranks by (median lag, file number).
// Ties go to the lower file (p3_final.py:33 min over (lag, k)); a candidate without a block share fails (p3_final.py:32).

// ---- Keys (M6) -------------------------------------------------------------------------------------------------------
// Rising check: a time that does not rise by more than this on the next row is a failure. p3_curve.py:17
inline constexpr double kRisingEps = 1e-6;
// A row gets its own fractional key when its value differs from the straight line by more than this. p3_curve.py:18, :24
inline constexpr double kFractionalKeyEps = 1e-6;
// A clean key is whole when within this of a whole file number (strict <). clean_keys.py:5
inline constexpr double kWholeFileTolerance = 1e-9;
// Retimers treat a time as a whole frame within this (AE and Nuke both). plan M6.7 (no script line; F21)
inline constexpr double kWholeFrameRetimerTol = 0.001;
// Decimals of the AI time written to the CSV (output only, not the key). p3_curve.py:25
inline constexpr int kCsvTimeDecimals = 4;

// ---- Tracking (M7.1, Appendix C) -------------------------------------------------------------------------------------
// Pictures per tracker call: the full picture plus kTrackWindowGrid x kTrackWindowGrid half-size windows. mp_track.py:10
inline constexpr int kTrackWindowGrid = 3;
// Window origins at quarter steps: x*w/kTrackWindowStepDiv (50 % overlap). mp_track.py:10
inline constexpr int kTrackWindowStepDiv = 4;
// People per picture from the pose landmarker (num_poses). mp_track.py:8
inline constexpr int kTrackNumPoses = 8;
// A point is visible when its visibility is above this (and inside the picture, 0 <= x,y <= 1). mp_track.py:15
inline constexpr double kTrackVisibilityMin = 0.5;
// Mapped points of a person (kTrackPointMap has this many rows). mp_track.py:3
inline constexpr int kTrackMappedPoints = 16;
// A person needs at least this many visible mapped points. mp_track.py:17 (18 and 21 are copies and never count)
inline constexpr int kTrackMinPoints = 9;
// A window result ranks this many points below the full-picture result. mp_track.py:18
inline constexpr double kTrackWindowPenalty = 0.5;
// Same person when the mean distance of the 12 body points is at most this share of the box height. mp_track.py:22
inline constexpr double kTrackDuplicateFrac = 0.25;
// Keep this many largest people per picture. mp_track.py:23
inline constexpr int kTrackKeepPeople = 4;
// Point map: tracker point (first) to pose landmark (second). mp_track.py:3 (IDX). Points 18 and 21 copy 17 and 20 (mp_track.py:16).
inline constexpr int kTrackPointMap[16][2] = {
    {5, 11}, {6, 12}, {7, 13}, {8, 14}, {9, 15}, {10, 16}, {11, 23}, {12, 24},
    {13, 25}, {14, 26}, {15, 27}, {16, 28}, {17, 31}, {19, 29}, {20, 32}, {22, 30}};
// The 12 body points (indices 5..16) used for the duplicate test. mp_track.py:22 (5:17)
inline constexpr int kTrackBodyPoints[12] = {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
// Line-up points: indices kLineUpFirstPoint .. kLineUpEndPoint-1 (shoulders to feet, 18 points). mp_line.py:5 (J=range(5,23)); mp_follow.py:4
inline constexpr int kLineUpFirstPoint = 5;
// mp_line.py:5, mp_follow.py:4
inline constexpr int kLineUpEndPoint = 23;

// ---- Start, size and position (M7.2, Appendix C) ---------------------------------------------------------------------
// Start offsets run from -kStartOffsetMin to max(kStartOffsetPad, plate - AI frames*r + kStartOffsetPad) (plate frames). mp_line.py:7
inline constexpr int kStartOffsetMin = -15;
// mp_line.py:7
inline constexpr int kStartOffsetPad = 15;
// A start offset is tested only when at least this share of AI frames land inside the plate. mp_line.py:16
inline constexpr double kStartOverlapFrac = 0.6;
// Analysis warp of the AI after the line-up: INTER_CUBIC, border replicate. Never stored or shown (plan M7.5). mp_apply.py:4
// Start offsets use the first kStartFirstPeople plate people against all AI people. mp_line.py:13
inline constexpr int kStartFirstPeople = 2;
// A start offset needs at least this many point pairs. mp_line.py:18
inline constexpr int kStartMinPairs = 30;
// RANSAC inlier threshold = kRansacThrFrac x median body height. mp_line.py:19, :21, :22
inline constexpr double kRansacThrFrac = 0.03;
// mp_line.py:19 (maxIters)
inline constexpr int kRansacIters = 3000;
// mp_line.py:19 (confidence)
inline constexpr double kRansacConfidence = 0.999;
// The script seeds OpenCV with 1 before each RANSAC call (mp_line.py:19). The port uses its own fixed seed (plan D2); value 1 is kept.
inline constexpr int kRansacSeed = 1;
// A start offset above this many plate frames moves the slot table; smaller ones are left to the walk. mp_apply.py:2 (off > 3); mp_line.py:23
inline constexpr int kSlotMoveFrames = 3;

// ---- Follow (M7.3, Appendix C) ---------------------------------------------------------------------------------------
// Size factors of the follow step, times the step-2 size. mp_follow.py:30
inline constexpr double kFollowSizeFactors[5] = {0.96, 0.98, 1.0, 1.02, 1.04};
// Time window of the pose match: +-kFollowTimeWindow plate frames. mp_follow.py:29 (R=6)
inline constexpr int kFollowTimeWindow = 6;
// A pose match needs the offset of the person smaller than this x body height. mp_follow.py:27
inline constexpr double kFollowPersonGate = 0.5;
// A pose match needs at least this many common points. mp_follow.py:24. Not named in the plan.
inline constexpr int kFollowMinCommonPoints = 9;
// Cost of a frame with no match in the time path. mp_follow.py:40
inline constexpr double kFollowMissingCost = 60.0;
// Cost cap of the size choice. mp_follow.py:38 (clip 0..50)
inline constexpr double kFollowCostCap = 50.0;
// Sentinel for a missing cost in the size choice; it is capped to kFollowCostCap. mp_follow.py:38 (1e3)
inline constexpr double kFollowMissingSentinel = 1e3;
// Cost per pixel of a time slip. mp_follow.py:40 (st = 3.0)
inline constexpr double kFollowSlipCost = 3.0;
// An AI frame is usable when its pose-shape error is below kFollowUsableFrac x body height. mp_follow.py:46
inline constexpr double kFollowUsableFrac = 0.06;
// Smoothing weight 1/(error + kFollowWeightOffset)^2. mp_follow.py:47
inline constexpr double kFollowWeightOffset = 2.0;
// Local straight-line smoothing sigma in frames. mp_follow.py:47
inline constexpr double kFollowSmoothSigma = 6.0;
// Robust local fit: rounds of reweighting. mp_follow.py:10
inline constexpr int kFollowRobustRounds = 6;
// Robust weight 1/(1 + (error/kFollowRobustScale)^2). mp_follow.py:11
inline constexpr double kFollowRobustScale = 4.0;
// Slope damping of the local fit: diag(1e-9, kFollowSlopeDamping*sum W). mp_follow.py:11
inline constexpr double kFollowSlopeDamping = 1e-3;
// Intercept regulariser of the local fit. mp_follow.py:11 (1e-9)
inline constexpr double kFollowInterceptGuard = 1e-9;

// ---- Fine-tune (M7.4, Appendix C) ------------------------------------------------------------------------------------
// AI frames used by the fine-tune: kRefineFrames frames evenly from kRefineFirstAi to the last one minus kRefineLastInset.
// refine.py:9 (linspace(3, len(A)-4, 14))
inline constexpr int kRefineFrames = 14;
// refine.py:9
inline constexpr int kRefineFirstAi = 3;
// refine.py:9 (end index len(A)-4 = last minus 3)
inline constexpr int kRefineLastInset = 3;
// Motion region of the fine-tune: sigma, threshold, dilation square, minimum pixels. refine.py:11-12
inline constexpr double kRefineMotionSigma = 2.0;
// refine.py:11 (strict >)
inline constexpr float kRefineMotionThr = 12.0f;
// refine.py:11 (np.ones((25,25)))
inline constexpr int kRefineMotionDilate = 25;
// refine.py:12
inline constexpr int kRefineMinPixels = 800;
// Gradient blur of the luma and Sobel aperture of the fine-tune. refine.py:7 (default 1.5), refine.py:8 (Sobel aperture 3: the 5 is the CV_32F depth argument)
inline constexpr double kRefineGradBlur = 1.5;
// refine.py:8
inline constexpr int kRefineSobelKsize = 3;
// Best of the AI frames within +-kRefineAiNeighbours of the frame. refine.py:14, :19
inline constexpr int kRefineAiNeighbours = 2;
// Start grid of the search: size in percent, then x and y shifts in pixels. refine.py:22-24
inline constexpr double kRefineStartSizePct[3] = {-2.0, 0.0, 2.0};
// refine.py:23-24 (x and y)
inline constexpr double kRefineStartShiftPx[3] = {-5.0, 0.0, 5.0};
// Nelder-Mead initial simplex steps: size in percent, shifts in pixels. refine.py:26
inline constexpr double kRefineSimplexStepPct = 0.8;
// refine.py:26
inline constexpr double kRefineSimplexStepPx = 2.5;
// Nelder-Mead tolerances and iteration limit. refine.py:26 (xatol, fatol, maxiter)
inline constexpr double kRefineXatol = 0.03;
// refine.py:26
inline constexpr double kRefineFatol = 1e-4;
// refine.py:26
inline constexpr int kRefineMaxIter = 70;
// Fine-tune warp of the AI: linear interpolation, border value 0 (not the analysis warp). refine.py:19; Appendix D10
// Guard on the standard deviation of a patch. refine.py:19 (1e-6)
inline constexpr double kRefineStdGuard = 1e-6;

// ---- Joint choice (M7.6, Appendix C) ---------------------------------------------------------------------------------
// Cost per frame of a file step that differs from the plate step. mp_witness3.py:9 (LAM)
inline constexpr double kJointLambda = 3.0;
// Candidate range: from min(today's pick, tracked - kJointRange) to max(today's pick, tracked + kJointRange). mp_witness3.py:11
inline constexpr int kJointRange = 2;
// A range wider than this keeps today's pick alone. mp_witness3.py:12
inline constexpr int kJointRangeCap = 8;
// Edge cost in percent over the row's best, capped at this. mp_witness3.py:13
inline constexpr double kJointPercentCap = 12.0;
// Cost of a backward step. mp_witness3.py:17 (1e3)
inline constexpr double kJointBackwardCost = 1e3;
// Tie step added to the tracked slot table: k * kJointTieStep. mp_witness3.py:4 (Appendix D12)
inline constexpr double kJointTieStep = 1e-6;
// Edge cost above this = no first-pass cost for that file (sentinel; mp_witness3.py:13 and :7 use 1e8 and 1e9). Comment only.

// ---- Line-up gates (M7, plan) ----------------------------------------------------------------------------------------
// Size differs by more than this = mismatch (also People). plan M7 (no script line)
inline constexpr double kLineUpSizeGate = 0.02;
// Position differs by more than this x picture height = mismatch. plan M7
inline constexpr double kLineUpPositionGate = 0.01;
// Start differs by more than this many frames = mismatch. plan M7 (distinct from kSlotMoveFrames, which is a script rule)
inline constexpr int kLineUpStartGate = 3;
// Share of AI frames that must be usable before position follows the person. plan M7.3
inline constexpr double kLineUpUsableFollow = 0.80;
// Under this share of usable AI frames the line-up is skipped and the normal analysis runs. plan M7.7
inline constexpr double kLineUpUsableSkip = 0.30;

// ---- Speed and live picture (plan D10, D12, D13) ---------------------------------------------------------------------
// Rows run side by side: min(3/4 of the hardware threads, kRowWorkerLimit). plan D13.2
inline constexpr int kRowWorkerLimit = 24;
// Tracker pool: N = clamp(logical cores / kTrackerCoresPerWorker, kTrackerPoolMin, kTrackerPoolMax). plan D10
inline constexpr int kTrackerPoolMin = 1;
// plan D10
inline constexpr int kTrackerPoolMax = 8;
// plan D10
inline constexpr int kTrackerCoresPerWorker = 4;
// At most kTrackerPicturesPerWorker x N pictures wait for the pool. plan D10
inline constexpr int kTrackerPicturesPerWorker = 2;
// Live Difference picture: width in pixels and the minimum time between pictures. plan D12
inline constexpr int kLivePictureWidth = 480;
// plan D12
inline constexpr int kLivePictureIntervalMs = 200;
// Speed targets (plan D13): 30 s in total, 20 s for the engine, shot 19 (about 100 HD frames). Comment only, not checked in code.

// ---- Helpers that depend on the picture height H (int) ----------------------------------------------------------------
// Values checked for H = 1080: smallWindow 49, largeWindow 97, ocSearchRadius 22, tileMargin 50, motionDilateSize 87,
// ocKernelSize(1.2) 11, ocKernelSize(2.0) 17, changedDilateSize(49) 49.

// Small tile side: round(kSmallTileFracH*H) | 1 (Python round halves to even: std::nearbyint, default mode). n10_verify.py:158
inline int smallWindow(int H) {
  return static_cast<int>(std::nearbyint(kSmallTileFracH * H)) | 1;
}

// Large tile side: round(kLargeTileFracH*H) | 1. n10_verify.py:159
inline int largeWindow(int H) {
  return static_cast<int>(std::nearbyint(kLargeTileFracH * H)) | 1;
}

// Correlation search radius N = round(kOcSearchFracH*H). n10_verify.py:161
inline int ocSearchRadius(int H) {
  return static_cast<int>(std::nearbyint(kOcSearchFracH * H));
}

// Grid margin = max(w_small//2 + N + kTileMarginExtra, w_large//2 + kTileMarginLargeExtra). n10_verify.py:162
inline int tileMargin(int H) {
  const int ws = smallWindow(H), wl = largeWindow(H), n = ocSearchRadius(H);
  return std::max(ws / 2 + n + kTileMarginExtra, wl / 2 + kTileMarginLargeExtra);
}

// Pixel limits of Part C and the lag rule scale with H/1080 (double). n10_verify.py:799-805
inline double pixelScale1080(int H) {
  return static_cast<double>(H) / 1080.0;
}

// Motion region dilation diameter: 2*int(kMotionDilateFracH*H)+1 (int truncation). prep_rg.py:45
inline int motionDilateSize(int H) {
  return 2 * static_cast<int>(kMotionDilateFracH * H) + 1;
}

// Gaussian kernel side of the correlation for sigma: int(round(sigma*kOcKernelScale + 1)) | 1. r10gpu.py:9
inline int ocKernelSize(double sigma) {
  return static_cast<int>(std::nearbyint(sigma * kOcKernelScale + 1.0)) | 1;
}

// Dilation kernel diameter of the shared area: max(1, round(kDilateWindows*w_small) | 1). n10_verify.py:278
inline int changedDilateSize(int wSmall) {
  return std::max(1, static_cast<int>(std::nearbyint(kDilateWindows * wSmall)) | 1);
}

}  // namespace shiftloom::ma::twopass::limits
