# RIFE "vanishing ball" — setup, cause, alternatives

Restored 2026-12-17 from the research agent's final report (original file deleted with the dev repo). File:line references point at the dev repo source at e6997376 (= this repo's restore commit).

**One-line answer.** Not a setting, not a resolution problem. RIFE 4.26 already runs at full 1920×1088, fp32, scale 1.0, no downscale, no TTA — and 4.26 is the newest model hzwer has published. The ball vanishes because of how RIFE works: motion is first estimated on a 1/16…1/64 pyramid where a 20–40 px ball is sub-pixel, and the output is a pure blend of two back-warped inputs with no synthesis network. If the coarse flow doesn't carry the ball to its mid position, nothing can paint it there. Upstream users report the identical symptom on 4.25/4.26. Fix = different model (C) or avoid RIFE Between on such shots.

## A. Current setup (file:line)

**Implementation / model**
- Pure PyTorch in a pinned Python subprocess worker (not ncnn/ONNX/TensorRT/LibTorch) — `framerepair/rife_worker.py`, client `framerepair/Rife.cpp`, `Rife.h`
- **RIFE v4.26 "HDv3"**: HF `hzwer/RIFE` @ `01fdc7e9…`, `RIFEv4.26_0921.zip` — `runtime/rife_setup.py:8-9,57-58`; only `RIFE_HDv3.py`, `IFNet_HDv3.py`, `flownet.pkl` unpacked (`:67-71`); `warplayer.py`/`loss.py` from Practical-RIFE @ `bbfd2ea9` (`:61,74-77`)
- Weights `flownet.pkl` 24,636,301 B, sha `45c7f741…`; `teacher.*`/`caltime.*` dropped, rest `strict=True` — `rife_worker.py:261-271`
- Wrapper says `version = 4.25` though archive is 4.26 — `RIFE_HDv3.py:21`, `rife_setup.py:281`
- torch 2.11.0+cu128 — `runtime/rife-runtime-lock.txt:15-16`
- Backends: `cuda:0` / `cpu`; missing CUDA = error `no_cuda`, never silent CPU — `rife_worker.py:245-252`. Host modes `Whole|RifeCpu|RifeCuda|Ffmpeg` — `engine/perf/Timing.h:18`, `Sampling.h:17-20`, `RifeBinding.cpp:20-45,98-108`
- Qualified CUDA profile: `max_padded_grid = 2,088,960` px (= 1920×1088 exactly), `request_deadline_secs 5`, 2.5 GiB reserve; profiles are measured/approved records — `runtime/setup.py:686`, `Rife.cpp:307-326`

**Network (pinned `IFNet_HDv3.py`)**
- `inference(img0,img1,timestep=0.5,scale=1.0)` → `scale_list=[16,8,4,2,1]/scale` → `return merged[-1]`; **no ensemble arg, no post-upscale** — `RIFE_HDv3.py:56-60`
- Five IFBlocks (`:92-100`); each downsamples by `1/scale`, two stride-2 convs (trunk at 1/(4·scale)), 8 residual 3×3 convs (`:56-90`). **block0 sees 120×68, trunk at 30×17 for 1080p.**
- Output: `merged = warped_img0·sigmoid(mask) + warped_img1·(1−mask)`; context net removed — `:158-168`. **Strictly a convex blend of the two back-warped inputs.** No correlation volume → no "search range" to widen.

**Every setting**

| Setting | Value | Where |
|---|---|---|
| scale | **fixed 1.0**; `scale<1` unusable (wrapper doesn't re-upscale; client rejects geometry) | `rife_worker.py:42-43,306`; `Rife.cpp:884` |
| Precision | **fp32, no autocast/half** | `rife_worker.py:42-43,261-272,305` |
| TTA/ensemble | **none**; unsupported since 4.21 | `IFNet_HDv3.py:142-149` |
| Timestep | **arbitrary** finite `0<t<1`, float64 wire, one pass per frame, not recursive | `Rife.cpp:803,845-847`; `rife_worker.py:317,322-323,339,344-345` |
| t origin | `fraction = phase − floor(phase)` | `Timing.cpp:108-130`; `Sampling.cpp:118,229-232` |
| Padding | replicate to ×64, cropped back: 1920×1080 → **1920×1088** | `rife_worker.py:69,298-307`; `Rife.cpp:823-829` |
| Resolution | **full Source frame, no downscale/proxy** | `Sampling.cpp:154,196`; `RifeBinding.cpp:12-16` |
| Colour | **host working space, no transfer conversion** — Nuke linear only; AE per project TRC | `nuke/MotionAlignNuke.cpp:965-979`; `after_effects/MotionAlignAE.cpp:545-553`; `Rife.h:76-78` |
| Range | per-pair `lo/hi` incl. [0,1], `span≥1`, wire `(p−lo)/span`, restored, never clamped | `Rife.cpp:806-817,852,901-905` |
| Contrast | FFmpeg draft **does** linear→sRGB before `minterpolate`; RIFE does not | `framerepair/Ffmpeg.cpp:30-31,67-73,95` |

## B. Cause

1. Ball is invisible where motion is first estimated (0.3–0.6 px at block0's trunk) → coarse flow follows body/background.
2. Blocks 1–4 predict small 3×3-conv residuals on warped inputs; a 100–300 px miss can't be corrected.
3. Output is blend-only: at the true mid position neither warp has the ball → background written there. Mask suppresses the inconsistent stale balls → *disappearing* rather than *ghosting*.
4. Fails exactly on pairs with large displacement vs object size (8→9, 26→27). `t=0.5` is the easiest timestep.
5. **Published confirmation**: Practical-RIFE #80 — after hzwer added the 1/16 block for 4.25, the same user: *"Fast objects in motion don't get shifted to the timestep position between f0 and f1 while visible artifacts are reduced… reverts to a frame blended appearance."* (#110: ghosting/trailing on 4.26.) arXiv 2608.07120 describes the class generally.

**Resolution?** No — full-res fp32; limit is scale-relative architecture + blend-only output; 4K wouldn't help and is outside our transport/profile.

**Settings ranked (honest):**
1. **No RIFE setting fixes it** — current config is already the best-quality one; 4.26 is newest; `scale 0.5` would make it worse.
2. **Colour-domain A/B** (feed BT.709/sRGB-encoded donors like the FFmpeg path does; decode after) — zero risk, low expected effect. `Rife.h:76-78`, `Rife.cpp:852`.
3. **Log `lo/hi/span` per pair** — only matters if `hi>1` (HDR/log/over-white → contrast compression + pair-to-pair pumping). SDR = no-op.
4. Rule out a non-RIFE loss: compare slot payload (`Sampling.cpp:245-247`) vs composite.
5. **Workaround today:** `Whole` sampling on tiny-fast-object shots (ball always present, stepped motion), or RIFE + slight motion blur on in-betweens.
6. Real fix: change model.

## C. Alternatives (2026-12-17)

Extreme ×2 = SNU-FILM Extreme LPIPS; arb Extreme ×16 = SNU-FILM-arb Extreme LPIPS (closest to our retime). Speeds measured on stated GPU; 4090@1080p is an *estimate*.

| Method | Code | Extreme ×2 | arb Extreme ×16 | Measured speed | 4090@1080p | Arb. t | Licence | Runtime |
|---|---|---|---|---|---|---|---|---|
| **GIMM-VFI F-P** | NeurIPS'24 ★408 | — | **0.058 (#1)** | R: 0.494 s @768p A100; F-P slower | ~0.6–1.3 s *est.* | native | S-Lab, non-commercial | PyTorch + external flow; ComfyUI node ★490 |
| **BiM-VFI** | CVPR'25 ★65 | 0.097; X-TEST×8 0.068 | **0.070 (#2)** | 0.151 s @768p A100, 6.9 M params | ~0.2 s *est.* | native | Research-only (KAIST) | PyTorch, conv (ONNX-able) |
| **VFIMamba** | NeurIPS'24 ★159 | best PSNR SNU extreme in its table | not listed | 77 ms @720p V100; 311 ms @1024² 2080Ti | ~0.04–0.15 s *est.* | yes | Apache-2.0 | PyTorch, Mamba CUDA kernels |
| UPR-Net-L | AAAI'23 | 0.092 | 0.092 | 0.053 s @768p A100 | ~0.07 s *est.* | yes | CC BY-NC-ND | PyTorch, conv |
| FILM | ECCV'22, TF2 | 0.0899 | recursive | 0.393 s @720p V100 | ~0.2 s *est.* | yes | Apache-2.0 | Official TF2; unofficial PyTorch |
| PerVFI | `mulns` | 0.090 | — | slow (external flow) | — | unverified | Apache-2.0 | PyTorch |
| SGM-VFI | CVPR'24 | — | — | 0.943 s @1024² 2080Ti | ~0.4 s *est.* | yes | unclear | PyTorch |
| AMT / EMA-VFI | CVPR'23 | — / 0.110–0.119 | 0.135 / 0.125 | 183–404 ms / 104 ms | — | yes | CC BY-NC / Apache | PyTorch |
| LDMVFI, EDEN, TLB-VFI, CBBD, SPEED | diffusion | top-third | — | multi-step | **>2 s: out** | yes | per paper | research |
| HFD 0.084, UGFI 0.086, MoMo 0.087, HermiteVFI, MGMVFI | 2025–26 | current ×2 leaders | — | unverified | — | mostly | unverified | research, immature |
| RIFE 4.26 (ours) | MIT | not ranked | 0.134 | ~35 ms @1024² 2080Ti | fast | yes | MIT | `rife-ncnn-vulkan` = same net, same artefact |
| Reference: Topaz Apollo/Chronos/Aion; Resolve Speed Warp; Nuke Kronos/OFlow | commercial | — | — | — | — | any | commercial | — |

**Recommendation**
- Best quality that fits: GIMM-VFI-F-P.
- Best speed/quality: BiM-VFI.
- Best permissive licence: VFIMamba (Apache-2.0).
- Bake off vs RIFE 4.26 on the user's exact pairs (8/9, 26/27). The worker isolates the model at one call (`rife_worker.py:306`).

## D. Bake-off results (Kamino-3 RTX 4090, 2026-12-17; files in `D:\ShiftloomBuild\vfi-bakeoff\`)

- RIFE 4.26: ~19 ms/frame, ball gone at 8.5 and 26.5.
- GIMM-VFI-F-P at DS_SCALE 0.5: ~751 ms, 6.4 GB, ball visible. Full res filled VRAM (~6 GB already used by other apps), spilled to system RAM and never finished.
- BiM-VFI full res: ~290 ms, 8.9 GB, ball soft/ghosty; at 26.5 it stays near the frame-26 position.
- VFIMamba: BLOCKED (no mamba_ssm/causal_conv1d wheels for Windows, no nvcc).
- Full clip 2x (45→89 frames, `full2x\`): RIFE mean 42 ms (16–18 ms rising to ~75 ms after ~18 frames, cause unknown), GIMM 708 ms, BiM 291 ms. Movies: `compare_2x_48fps.mov`, `rife426_2x_48fps.mov`, `gimm_2x_48fps.mov`, `bim_2x_48fps.mov`, `source_24fps.mov`.

**Sources:** Practical-RIFE https://github.com/hzwer/Practical-RIFE (#80, #110) · rankings https://github.com/AIVFI/Video-Frame-Interpolation-Rankings-and-Video-Deblurring-Rankings · GIMM-VFI https://github.com/GSeanCDAT/GIMM-VFI · BiM-VFI https://github.com/KAIST-VICLab/BiM-VFI · VFIMamba https://github.com/MCG-NJU/VFIMamba · UPR-Net https://github.com/srcn-ivl/UPR-Net · FILM https://github.com/google-research/frame-interpolation · SGM-VFI https://github.com/MCG-NJU/SGM-VFI · AMT https://github.com/MCG-NKU/AMT · EMA-VFI https://github.com/MCG-NJU/EMA-VFI · PerVFI https://github.com/mulns/PerVFI · LDMVFI https://github.com/danier97/LDMVFI
