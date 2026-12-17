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
