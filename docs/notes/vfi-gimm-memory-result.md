# P2b: GIMM-VFI (ds 0.5, fp32) and BiM-VFI memory / speed measurement

Host Kamino-3, RTX 4090 (23.99 GiB total, ~1.1 GiB used by the desktop at start; free at process start 22.50 GiB).
Frames: shot-28 source, pair 26/27 (`D:\ShiftloomBuild\vfi-bakeoff\fullres\src_26.png`, `src_27.png`, the same PNGs the bake-off used).
Every run was its own process: `torch.cuda.set_per_process_memory_fraction(0.896)` (21.49 GiB allowed), an in-process 45 s watchdog, memory logged in-process, no external watcher.
The runner is `p2b\p2b_run.py`. Per-run JSON and logs are `p2b\<tag>.json`, `.log`, `.err`.
Precision is fp32, no autocast, for both models. GIMM is always `ds_factor 0.5` with full-size output.

## Result table

Peak alloc and peak reserved are `torch.cuda.max_*` for that frame (the peak counter is reset before each frame).
"Free before/after" is `torch.cuda.mem_get_info()[0]` in GiB just before and just after the frame. It is taken before any `empty_cache`, so a frame that follows another in the same process starts with the allocator's memory already held (before = after).
The ms figure is the model call only, CUDA-synchronised. Rows marked "warm frame" are the first call in the process, with default cupy cache already populated.

| model | size | precision | t | peak alloc (GiB) | peak reserved (GiB) | free before / after (GiB) | ms per frame | stage | finished | image |
|---|---|---|---|---|---|---|---|---|---|---|
| GIMM-VFI-F ds 0.5 (reused) | 1920x1080 | fp32 | 0.5 (8.5 and 26.5) | 5.10 (5218 MiB) | 6.27 (6422 MiB) | not logged | ~751 | n/a | y (reused) | `D:\ShiftloomBuild\vfi-bakeoff\gimm_ds05_08.5.png`, `...\gimm_ds05_26.5.png` |
| BiM-VFI (reused) | 1920x1080 | fp32 | 0.5 (8.5 and 26.5) | 5.9 GB as reported (5.72 GiB re-measured below) | 8.9 as reported (8.68 GiB re-measured below) | not logged | ~290 | n/a | y (reused) | `D:\ShiftloomBuild\vfi-bakeoff\bim_08.5.png`, `...\bim_26.5.png` |
| BiM-VFI | 1920x1080 | fp32 | 0.25 | 5.721 | 8.680 | 13.748 / 13.748 | 302.5 | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\bim1080n_26.25.png` |
| BiM-VFI | 1920x1080 | fp32 | 0.75 | 5.721 | 8.680 | 13.748 / 13.748 | 309.9 | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\bim1080n_26.75.png` |
| BiM-VFI (warm frame, t=0.5, same process) | 1920x1080 | fp32 | 0.5 | 5.721 | 8.680 | 22.418 / 13.748 | 834.6 | full model | y | not saved (warm-up only) |
| GIMM-VFI-F ds 0.5 | 1920x1080 | fp32 | 0.25 | 5.098 | 6.271 | 16.148 / 16.148 | 755.1 | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\gimm1080_26.25.png` |
| GIMM-VFI-F ds 0.5 | 1920x1080 | fp32 | 0.75 | 5.098 | 6.271 | 16.148 / 16.148 | 730.8 | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\gimm1080_26.75.png` |
| GIMM-VFI-F ds 0.5 (warm frame, t=0.5, same process) | 1920x1080 | fp32 | 0.5 | 5.049 | 6.271 | 22.244 / 16.148 | 1494.7 | full model | y | not saved (warm-up only) |
| GIMM-VFI-F ds 0.5, input bicubic 3840x2160 | 3840x2160 (padded 3840x2176) | fp32 | 0.5 | 17.059 at failure | 17.834 at failure | 22.375 (after model load) / 13.42 (at failure) | none (no frame completed) | CUDA OOM in the FlowFormer motion estimator: `gimmvfi_f.py:115 cal_bidirection_flow`, `transformer.py:62`, `encoder.py:548` (CostPerceiverEncoder), `encoder.py:440`, `encoder.py:76` (patch-embed conv). It tried to allocate 15.88 GiB with 8.80 GiB already allocated and a 21.49 GiB cap. | **n** (does not fit) | none (`p2b\src4k_26.png` and `src4k_27.png` are the scaled inputs) |
| BiM-VFI, input bicubic 3840x2160 | 3840x2160 | fp32 | 0.5 | 18.074 at failure | 21.287 at failure | 22.465 (after model load) / 2.626 (at failure) | none (no frame completed) | CUDA OOM in the synthesis network at the full-resolution pyramid level: `bim_vfi.py:202 forward`, `forward_one_lvl`, `sn.py:78` (`conv_up3`, activation). It tried to allocate 1.99 GiB with 17.54 GiB allocated and about 2.0 GiB reserved but unallocated, against the 21.49 GiB cap. | **n** (does not fit) | none |
| GIMM-VFI-F ds 0.5, cold cupy cache, first frame | 1920x1080 | fp32 | 0.5 | 5.049 | 6.271 | 22.244 / 16.148 | **1542.9** first frame (the warm-cache first frame was 1494.7, so +48 ms) | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\gimm1080cold_26.50.png` |
| BiM-VFI, cold cupy cache, first frame | 1920x1080 | fp32 | 0.5 | 5.721 | 8.680 | 22.418 / 13.748 | **1737.2** first frame (the warm-cache first frame was 834.6, so +903 ms) | full model | y | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\bim1080cold_26.50.png` |

Averages of the two timed frames at 1080p: GIMM 743 ms, BiM 306 ms. The reused GIMM row (751 ms) and the new rows agree. The new BiM rows (302 and 310 ms) are within a few percent of the reused 290 ms.

## Cold cupy kernel cache

- Method: `CUPY_CACHE_DIR` pointed at a fresh empty folder under `p2b\` (`cupycache_gimm_cold`, `cupycache_bim_cold`), one process per model, a single first frame at t=0.5 with no warm-up call.
- The cache folders confirm cupy used them. GIMM wrote 1 file (softsplat), BiM wrote 6 files (costvol and related kernels).
- GIMM: first frame 1542.9 ms. The process took 7.62 s in total, 5.71 s of it to load.
- BiM: first frame 1737.2 ms. The process took 3.84 s in total, 1.77 s of it to load.
- The "warm-cache first frame" figures above (1494.7 and 834.6 ms) use the default cupy cache, already populated by earlier runs. They still include one-time cudnn and allocator warm-up. The cold-cache cost attributable to kernel compilation is therefore about +48 ms for GIMM and about +900 ms for BiM.

## 1:1 ball crops, GIMM (ds 0.5) vs RIFE 4.26 vs BiM

These use the existing bake-off frames (nothing re-rendered). Crop boxes are the ones the bake-off used: frame 8.5 is (560,0,1160,330), frame 26.5 is (560,520,1160,920). The pixels are not rescaled.

- `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\crops_08.5_gimm-rife-bim.png` (side by side: GIMM | RIFE | BiM)
- `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\crops_26.5_gimm-rife-bim.png` (side by side: GIMM | RIFE | BiM)
- Single crops: `p2b\crop_gimm-ds0.5_08.5.png`, `crop_rife426_08.5.png`, `crop_bim_08.5.png`, `crop_gimm-ds0.5_26.5.png`, `crop_rife426_26.5.png`, `crop_bim_26.5.png`.

What the crops show (I looked at both side-by-side images):
- Frame 8.5: GIMM has a ball-shaped object near the top of the crop, with a smeared outline but a clear shape. RIFE shows no ball. BiM shows a faint, blurred, low-contrast ball lower in the crop.
- Frame 26.5: GIMM's ball is round and fairly sharp, with the leg and shoe visible. RIFE's ball is absent; the leg is ghosted. BiM's ball is round but soft, with a ghosted leg below it.

## Notes and deviations

- **Slicing edits.** The earlier session's edits in `fullres\GIMM-VFI` (`encoder.py` `CostPerceiverEncoder.forward`, `twins.py` `GlobalSubSampleAttnRPEContext.forward`) are active only when the env vars `FF_CHUNK` / `FF_ATTN_CHUNK` are set above 0. Their default is 0, which takes the original code path. Both were unset for every run; each JSON records them as null. Nothing was reverted or deleted. The 4K GIMM failure shows the same 15.88 GiB allocation as the earlier ds 1.0 run `A-fp32`, because at 4K with ds 0.5 the FlowFormer sees about 1920x1088, the same size as 1080p at ds 1.0.
- **Invocation reuse.** The earlier ds 0.5 fp32 run was `scripts\run_gimm.py` (repo copy in `repos\GIMM-VFI`, `--ds-factor 0.5`, `torch.no_grad`, no autocast, `sample_coord_input(..., upsample_ratio=0.5)`, `model(xs, ci, t=ts, ds_factor=0.5)`). My runner makes the same calls. It loads the `fullres\GIMM-VFI` copy (with the chunk branches inactive) and takes t from the command line. The memory cap (0.896) and the watchdog are added. BiM uses `repos\BiM-VFI` read-only with the same call as `scripts\run_bim.py` (`pyr_level 6`, `scale_factor 0.5` / `ratio 2`, which the model ignores). Only `time_step` varies.
- **Extra BiM run kept.** The first BiM 1080p run (tag `bim1080`, files `p2b\bim1080_26.25.png`, `bim1080_26.75.png`) called `torch.cuda.empty_cache()` between frames. That made later frames slower (414 and 425 ms), because the allocator had to re-acquire memory. I turned this off (it is now only active with `P2B_EMPTY=1`) and re-ran as `bim1080n`. The table uses `bim1080n`, which matches how the bake-off timed frames. `bim1080` is kept, not deleted. Its peaks were the same (5.722 / 8.697 GiB).
- **Two GIMM 4K runs.** `gimm4k` (first run) and `gimm4k2` (same run with better stage capture, because the first only showed PyTorch-internal frames). Both OOM the same way. The table's stage comes from `gimm4k2.json`.
- **4K OOM scope.** Both 4K OOMs are against the 0.896 cap (21.49 GiB). I did not test whether either would fit with the cap removed, because the cap is part of the run rules. BiM at 4K had already allocated 17.54 GiB and still needed 1.99 GiB at the final decoder level with other layers still to come, so it is close to or beyond what this card can hold.
- Free before/after in the t=0.25 and t=0.75 rows is equal because the allocator kept the memory from the preceding warm frame. The first frame in each process shows the real drop (BiM 22.418 to 13.748 GiB, GIMM 22.244 to 16.148 GiB).
- The t=0.25 and t=0.75 images were saved but not inspected visually (no ball-visibility judgement was requested for them).
- Nothing was left running. Preflight before every GPU run: no AfterFX, no build processes, no other python GPU job (only the two `windows-mcp` python processes, no GPU use). GPU used about 1.1 GiB by the desktop.

## P2c (4K)

Measured 2026-12-17 on Kamino-3 (RTX 4090, 23.99 GiB total, 22.50 GiB free at process start). Runner: `p2c\p2c_run.py`, a copy of `p2b_run.py` extended with ds, cap and frame-pair arguments. Logging is unchanged: max allocated/reserved, `mem_get_info` before/after, 45 s in-process watchdog, one process per run. Each run does one warm-up frame and then the measured frame at t=0.5. All sizes are full 3840x2160 output (GIMM pads to 3840x2176 internally). 4K inputs are the bicubic-scaled shot-28 frames; `src4k_26/27` are reused from `p2b`, and `src4k_08/09` were made in `p2c` the same way. Preflight before every GPU run found no AfterFX and no build processes. The only python processes were the two windows-mcp ones, and nothing else was using the GPU.

| Model | Size | ds | Cap | Pair / t | Peak allocated | Peak reserved | Free before / after (GiB) | ms per frame | Failing stage | Finished | Image |
|---|---|---|---|---|---|---|---|---|---|---|---|
| GIMM-VFI fp32 | 3840x2160 | 0.25 | 0.896 (21.49 GiB) | 26/27, 0.5 | 5.517 GiB | 8.877 GiB | 15.119 / 13.543 (warm frame: 22.104 / 15.119) | 796.4 (warm first frame 1534.0) | none | **yes** | `p2c\gimm4k_ds025_26.50.png` |
| GIMM-VFI fp32 | 3840x2160 | 0.25 | 0.896 | 08/09, 0.5 | 5.517 GiB | 8.877 GiB | 15.119 / 13.543 (warm frame: 22.104 / 15.119) | 810.9 (warm first frame 1522.4) | none | **yes** | `p2c\gimm4k_ds025_f08_08.50.png` |
| BiM-VFI | 3840x2160 | n/a (ignored by the model) | **none (whole card)** | 26/27, 0.5 | 21.531 GiB | **32.686 GiB** | 0.0 / 0.0 (warm frame: 22.277 / 0.0) | 22049.8 (warm first frame 17885.6) | none (no OOM) | **yes, see caveat** | `p2c\bim4k_nocap_26.50.png` |
| BiM-VFI, tiled synthesis | 3840x2160 | n/a | 0.896 | 26/27, 0.5 | not run | not run | not run | not run | not run | not run | not run |

Earlier P2b rows for reference (both 0.896 cap, both OOM): GIMM ds 0.5 died in the FlowFormer patch-embed conv (15.88 GiB request); BiM died in final-level `sn.py:78` after 17.54 GiB allocated.

Caveats and notes:
- **GIMM at 4K works with ds 0.25.** The motion is then estimated at about 960x540, the same pixel size as 1080p at ds 0.5. Peak allocated is 5.5 GiB and the frame takes about 0.8 s, so there is plenty of headroom under the cap. This is the same pixel work for the flow as the 1080p ds 0.5 case, so ds is effectively a resolution-dependent setting (0.5 at 1080p, 0.25 at 4K).
- **BiM at 4K without a cap only "finishes" by going past physical VRAM.** Peak allocated is 21.53 GiB, below the 23.99 GiB card, but the allocator's peak reserved is 32.69 GiB, which is more than the card has. On Windows (WDDM) that means the driver spilled to shared system memory; the free-memory readings of 0.0 GiB show the card was completely full. The two frames took 17.9 s and 22.0 s, against 0.4 s at 1080p. The whole process took 43.28 s, so it finished only 1.7 s before the 45 s watchdog. I did not measure how much of the time is spill versus compute. I treated "finished" literally, as the task defined it. Whether 22 s per frame counts as "works at 4K" is for the plan to decide. With the 0.896 cap it still does not fit (P2b).
- **BiM tiled-synthesis variant (action 4) was not run.** The task said to run it only if the uncapped BiM run failed, and that run finished. `bim-tiled\` and `p2c\bim-tiled.diff` were therefore not created. If the plan counts the spill-dependent 22 s result as a fail, action 4 is the next step and has not been done.
- The 4K ball crops were not run for BiM (not in the list).
- **First attempt at the frame 8.5 run failed for a command-line reason, not a model reason.** PowerShell turned the unquoted argument `08,09` into the numbers 8,9, so the runner looked for `src_8.png` and raised FileNotFoundError at peak 0.115 GiB. It was re-run with the argument quoted and succeeded; the table shows the re-run.

### 1:1 ball crops at 4K scale: GIMM 4K native (ds 0.25) vs GIMM 1080 (ds 0.5) upscaled x2

Crop boxes are the P2b boxes scaled x2: frame 8.5 is (1120,0,2320,660), frame 26.5 is (1120,1040,2320,1840). The 1080p comparison frame is the existing `gimm_ds05_{08.5,26.5}.png`, upscaled to 3840x2160 with bicubic and then cropped. The pixels are 1:1, with no further scaling.

- `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2c\crops4k_08.5_gimm4k-vs-1080up.png` (left: 4K native, right: 1080 upscaled)
- `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2c\crops4k_26.5_gimm4k-vs-1080up.png`
- Single crops: `p2c\crop4k_gimm-ds0.25_{08.5,26.5}.png`, `p2c\crop4k_gimm1080-ds0.5-up2x_{08.5,26.5}.png`. Script: `p2c\p2c_crops.py`.

What the frame 26.5 sheet shows (I looked at it): the ball, leg and shoe are in the same place and the same shape in both. At the size I viewed the sheet I could not see a clear sharpness difference between 4K native and the upscaled 1080 frame (the 4K one may be marginally crisper on crowd and banner edges). There is no new artifact or ghosting at 4K. The 4K-native frame 8.5 sheet was not inspected visually; only its file was produced.

Run files in `p2c\`: `gimm4k_ds025{,_f08}.{json,log,err}`, `bim4k_nocap.{json,log,err}`.

## P2c-2 (BiM 4K tiled)

Measured 2026-12-17 on Kamino-3 (RTX 4090, 23.99 GiB total, 22.50 GiB free at process start). Action 4 of P2c, run because the uncapped 22 s BiM frame spilled into shared system memory and counts as not fitting.

**What was changed.** `bim-tiled\` is a copy of BiM's `modules\` and `utils\` (originals under `repos\BiM-VFI` untouched; weights are only read from `repos\BiM-VFI\pretrained\bim_vfi.pth`). Two files differ, exact diff in `p2c\bim-tiled.diff`: `modules\components\bim_vfi\sn.py` and `bim_vfi.py`.
- Only the synthesis-network (`self.sn`) call of the final pyramid level (`level == 0`, full resolution) is tiled. Flow estimation, feature extraction (`mfe`, `cfe`), `bimfn`, `caun` and all coarser levels run as before. The `sn` call at level 1 and 2 is untiled.
- Inside that call, the three warps stay on the full frame (`grid_sample` over the whole image, which is also what the untiled network does). Only the convolution stack (`conv_down1..conv_out`), which is where the OOM happened (`sn.py:78 conv_up3`), runs per tile. Each tile gets the matching crops of every tensor that stack consumes: the stacked warped images plus occlusion map (full resolution), the warped context features at full, 1/2 and 1/4 resolution (cut at x/2 and x/4). The per-tile 4-channel output is blended back into a full-frame buffer, and the final occlusion mask and merge are then computed on the full frame exactly as in the original code.
- Why the warps are not cropped: cropping flows and features before the warp would change `grid_sample` coordinates and sample outside the tile as zeros, so the tiled picture would differ from the untiled one. This is the one place where I read "feed each tile the matching crops of every input" as "crop the warped inputs", not the raw flows and features.
- Tile grid: cuts at multiples of 8 on the padded frame (3840x2176 at 4K, 1920x1152 at 1080p). Overlap is 128 px (64 px on each side of every cut, above the requested minimum of 64). The linear blend ramp is centred on the cut and is 56 px wide; outside it the weights are 0 or 1. A 36 px guard on each side of the overlap keeps the weights at 0 where the tile's convolution border is contaminated. The stack's receptive-field radius, computed by hand from the layers, is about 32 px. The 1080p and 4K differences below back this up.

Runner: `p2c\p2c_tiled_run.py` (same logging as `p2c_run.py`: max allocated/reserved, `mem_get_info` before/after, self-ending 45 s watchdog, one process per run, run with cap 0.896). Helpers: `p2c\p2c_tiled_diff.py`, `p2c\p2c_tiled_crop.py`. Preflight before each GPU run: no AfterFX, no build processes; GPU at 245 MiB used; the only python processes were windows-mcp and two others with no readable command line and no GPU memory (GPU stayed at 245 MiB).

| Size | Tiles | Overlap | Cap | Pair / t | Peak allocated (GiB) | Peak reserved (GiB) | Free before / after (GiB) | ms per frame | Finished | 1080p max diff | Image |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 3840x2160 | 2x2 | 128 px | 0.896 (21.49 GiB) | 26/27, 0.5 | 18.073 | 20.781 | 2.858 / 1.410 (warm frame: 22.277 / 2.858; warm peaks 18.074 alloc / 19.734 reserved) | 1159.5 (warm first frame 1771.9) | **yes** | n/a | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2c\bimtiled4k_2x2_26.50.png` |
| 1920x1080 | 2x2 | 128 px | 0.896 | 26/27, 0.5 (no warm-up, first frame) | 4.806 | 6.041 | 22.418 / 16.387 | 785.7 (cold first frame, not comparable to a warm frame) | **yes** | **1 of 255** (see below) | `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2c\bimtiled1080_2x2_26.50.png` |

3x3 was not run (the task said to try it only if 2x2 still ran out of memory; it did not).

**Tiling does not change the picture.**
- 1080p: tiled vs the untiled 1080p frame, same pair and t. Maximum absolute 8-bit difference **1**, mean 0.0034, 21,027 pixels differ by 1 and none by more than 1. The untiled reference is `p2b\bim1080cold_26.50.png` (single first frame, no warm-up, same inputs `src_26/27.png`), because `p2b\bim1080n_26.50.png` does not exist (that run saved only t=0.25 and 0.75). I did not re-render an untiled frame.
- 4K (extra check, no GPU): tiled vs the existing uncapped untiled 4K frame `p2c\bim4k_nocap_26.50.png`. Maximum difference **1**, mean 0.00017, no pixel differs by more than 1. A difference of 1 is what reordering float arithmetic gives after rounding to 8 bits.
- Seam: 512x512 crop at 1:1 centred on the centre cross of the 4K frame (cuts at padded y=1088, x=1920): `D:\ShiftloomBuild\vfi-bakeoff\fullres\p2c\bimtiled4k_2x2_seamcrop_26.50.png`. I looked at it; shirt, hand and crowd run across both seams with no visible discontinuity.

**Caveats.**
- It fits, but not with a large margin. Peak allocated is 18.07 GiB and peak reserved 20.78 GiB against the 21.49 GiB cap; 1.41 GiB of the card is free after the measured frame. Peak allocated is the same as the 18.07 GiB the untiled run had already reached before it failed, so the peak is now in an earlier stage (flow/feature stage at full or half resolution), which this change did not touch. Smaller peaks would need work on those stages, which was out of scope. Peak reserved of 20.78 GiB is below the 23.99 GiB card, so nothing spills into shared memory (the uncapped untiled run reserved 32.69 GiB).
- Speed: 1159.5 ms for the measured frame at 4K, against 22,049.8 ms for the uncapped untiled spilling run. The 785.7 ms at 1080p is a cold first frame, not a warm one, so it says nothing about the cost of tiling (the untiled cold first frame was 1737.2 ms; the untiled warm frame was about 300 ms).
- The 4K inputs are the bicubic-scaled shot-28 frames (not native 4K footage), as in the other P2c rows.
- Only pair 26/27 at t=0.5 was run at 4K. One frame measured after one warm-up, as asked; no repeated runs.
- Extra files created in `bim-tiled\`: `sn.orig.py` and `bim_vfi.orig.py` (pristine copies, used for reference when making the diff; the diff itself is against `repos\BiM-VFI`). Nothing was deleted or changed outside `bim-tiled\` and `p2c\` (new files only) and this results file (appended).
- Run files: `p2c\bimtiled4k_2x2.{json,log,err}` and `p2c\bimtiled1080_2x2.{json,log,err}`. The row "BiM-VFI, tiled synthesis ... not run" in the P2c (4K) table above is superseded by this section.
