# VFI engines pins (P1): sources, weights, patches, wheel closure, padding and t rules

Task P1 of `docs/notes/vfi-engines-plan-r2.md` (USER APPROVED 2026-12-17). Research only, read-only.
Written 2026-12-17 on Dathomir (Linux) and Kamino-3 (Windows, `ssh nick@kamino-3`, reads under
`D:\ShiftloomBuild\vfi-bakeoff\` only). Nothing was installed, no model was run, no bake-off file was changed.
Helper `.ps1` files left on Kamino-3 are listed in section 10.

Evidence keys: **[K]** read on Kamino-3 (bake-off `venv-main`: CPython 3.11.9, torch 2.11.0+cu128,
Windows), **[L]** read on this Linux host from the downloaded archives or the Shiftloom RIFE runtime
(`~/.local/share/ShiftloomPlugins/runtime/python/rife/venv`, CPython 3.12.9), **[PyPI]** PyPI JSON API
`https://pypi.org/pypi/<name>/<version>/json`, **[HF]** Hugging Face HTTP headers / API,
**[B]** `D:\ShiftloomBuild\vfi-bakeoff\report.md`.

Line numbers for GIMM-VFI and BiM-VFI sources refer to the files inside the pinned archives (section 1),
paths relative to the archive root folder, before the three patches (section 3) are applied.

## 0. Summary

| P1 item | Status |
| --- | --- |
| Exact old/new text for the three GIMM compatibility patches | answered (section 3, from `git diff` on Kamino-3) |
| Minimal source file set per model and how BiM imports resolve | answered (section 4): GIMM 46 files, BiM 11 files |
| Every import-time / construct-time download and how to disable it offline | answered (section 5). One real download exists: timm fetches ImageNet `twins_svt_large` weights when GIMM is constructed (it happened in the bake-off). Two ways to make it offline are given; one needs a decision (section 5.1) |
| Complete `pip install --no-deps` closure, wheel availability for CPython 3.12.9 win_amd64 + manylinux x86_64, provenance | answered (section 6). No wheel is missing. Not-proven versions are listed in section 6.4 |
| Arbitrary t, padding, input range per model; GIMM `ds_factor` 0.5 padding and where it is set | answered (section 7) |
| `bim_vfi.pth` download recipe with `urllib` + sha256 | proven by one verified download (section 2.3): 82,749,822 B, sha256 match, 5.8 s |
| sha256 of the two GitHub source archives at the pinned commits | answered (section 1) |

Disqualifiers: none found. Nothing on the inference path needs `nvcc` (section 5.4) and every binary
wheel needed exists for CPython 3.12 on both platforms (section 6).

Open items that need a decision before T2 (not blockers for GIMM or BiM): section 5.1 (how the twins weights
are provided offline) and the two version differences against the plan text (section 6.3).

## 1. Sources (GitHub archives at the pinned commits)

Downloaded 2026-12-17 with `curl -L` from `https://codeload.github.com/<owner>/<repo>/zip|tar.gz/<commit>`
(same bytes as `https://github.com/<owner>/<repo>/archive/<commit>.zip`); sha256 computed locally [L].
GitHub gzip header mtime is 0 for both tarballs (deterministic). Either kind works; the RIFE setup
(`runtime/rife_setup.py:54-58,171-191`) unpacks a zip with a member allowlist, so zip is listed first.

| Repo | Commit | Archive | Bytes | sha256 |
| --- | --- | --- | --- | --- |
| GSeanCDAT/GIMM-VFI | `dbc56449994a3c2e045d46fd46bed570239913f8` | zip | 102,059,615 | `0480f0281bd29d6eaa2a0afdee78a12298bb4c2d0dc44780c2809187ee23ed77` |
| GSeanCDAT/GIMM-VFI | `dbc56449994a3c2e045d46fd46bed570239913f8` | tar.gz | 101,918,607 | `1b48d3eca442c307214e874440a2d9b614257c58a95952fa44586be699c53126` |
| KAIST-VICLab/BiM-VFI | `df79cbcad4214d48911040def459174d0a4c9791` | zip | 18,070,452 | `68c1fe3139f4c831f8c7327d881b53cba9a894c1c8c7dda9547cc0cc6bc90a50` |
| KAIST-VICLab/BiM-VFI | `df79cbcad4214d48911040def459174d0a4c9791` | tar.gz | 18,041,774 | `1f78ed8c8deb207ae0878806cb9b91962591ebe333c8f61cae05755f186f4572` |

- Archive root member: `GIMM-VFI-dbc56449994a3c2e045d46fd46bed570239913f8/` (137 entries) and
  `BiM-VFI-df79cbcad4214d48911040def459174d0a4c9791/` (116 entries) [L].
- The GIMM-VFI zip is 102 MB because of `assets/*.gif` (51.3 + 19.0 + 7.0 MB) and `demo/2k_input_frames/*.png`;
  the staged file set is 292,285 B (section 4.1). BiM-VFI zip has no `LICENSE` file; GIMM-VFI `LICENSE` is
  "S-Lab License 1.0" (fact only; no licence work in P1).
- Same commits on Kamino-3: `git -C D:\ShiftloomBuild\vfi-bakeoff\repos\GIMM-VFI rev-parse HEAD` =
  `dbc5644…`, `…\BiM-VFI` = `df79cbc…` [K]. GIMM-VFI working copy there has exactly three modified files
  (`configs.py`, `module_config.py`, `softsplat.py`, section 3); BiM-VFI has no tracked change (`git diff --stat` empty) [K].

## 2. Weights

### 2.1 GIMM-VFI-F-P checkpoints (Hugging Face `GSean/GIMM-VFI`, rev `ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1`)

| File | URL | Bytes | sha256 |
| --- | --- | --- | --- |
| `gimmvfi_f_arb_lpips.pt` | `https://huggingface.co/GSean/GIMM-VFI/resolve/ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1/gimmvfi_f_arb_lpips.pt` | 122,823,503 | `f2d52a1424d857a921e56fb82d9312ec27d58bbcbd58a7c3534593b9e6157858` |
| `flowformer_sintel.pth` | `https://huggingface.co/GSean/GIMM-VFI/resolve/ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1/flowformer_sintel.pth` | 65,066,969 | `a7ae0cf958312bea17a0b01fe95b34a4fe3ff0c937d0dee3afeec872bd506ac8` |

- [HF] `HEAD` on each `resolve` URL: `HTTP/2 302`, `x-repo-commit: ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1`,
  `x-linked-size` as above, `x-linked-etag` = the sha256 above (LFS content digest). The HF tree API
  (`/api/models/GSean/GIMM-VFI/tree/<rev>`) lists the same `lfs.oid` and `size`.
- [K] `Get-FileHash` on the bake-off copies gives the same sizes and digests;
  `pretrained_ckpt\.cache\huggingface\download\*.metadata` record the same revision and etags.
- [K] `torch.load(..., weights_only=True)` works for both. `gimmvfi_f_arb_lpips.pt` is a dict with one key
  `state_dict` (639 tensors, no `module.` prefix), which is what `src/video_Nx.py:115` loads with `strict=True`.
  `flowformer_sintel.pth` is an OrderedDict of 410 tensors, every key starts with `module.`
  (prefixes: `memory_encoder.feat_encoder` 74, `memory_encoder.cost_perceiver_encoder` 203,
  `memory_decoder.*` 58, `context_encoder.svt` 74, `memory_encoder.channel_convertor` 1); it is loaded by the
  model itself (section 5.3), not by the caller.
- `pretrained/` on the Kamino copy of BiM-VFI and `pretrained_ckpt/` on GIMM-VFI are untracked (`??`) [K].

### 2.2 BiM-VFI checkpoint

`bim_vfi.pth`, 82,749,822 B, sha256 `510cbcb07a7f8fcb17b4da241bbee2a6e20a8eb9bb423cf4df4815b7cd6d1cc0`.
Only source: the README link `https://drive.google.com/file/d/18Wre7XyRtu_wtFRzcsit6oNfHiFRt9vC/view?usp=sharing`
(`README.md:97`; file id `18Wre7XyRtu_wtFRzcsit6oNfHiFRt9vC`). The bake-off copy hashes to the same value [K].
[K] `torch.load(..., weights_only=True)` fails (`UnpicklingError`); with `weights_only=False` it is a dict with
keys `epoch` (int), `iteration` (int), `model` (OrderedDict, 174 float32 tensors, first keys `mfe.conv.weight`,
`mfe.conv.bias`, `mfe.layer0.0.conv1.weight`), `optimizer` (dict), `lr_scheduler` (dict), `run_id` (str).
The model needs only `ck["model"]`, loaded with `load_state_dict(...)` as the bake-off did (`scripts\run_bim.py`).
The HF mirror `SKitsu/bim_vfi` is not used (plan r2 open unknown 2).

### 2.3 Proven download recipe for `bim_vfi.pth` (urllib only, Google Drive confirm page)

Run once from a fresh empty directory on 2026-12-17 [L]: `python3 gdrive_fetch.py <id> dl-bim <sha>` printed
`bytes=82749822 sha256=510cbcb0… match=True secs=5.8`; `sha256sum` on the file agreed.
What the server does [L]: `GET https://drive.google.com/uc?export=download&id=<id>` answers `303` to
`https://drive.usercontent.google.com/download?...`, which returns `text/html` titled
"Google Drive - Virus scan warning" containing
`<form action="https://drive.usercontent.google.com/download">` with hidden fields
`id`, `export=download`, `confirm=t`, `uuid` (a per-request token). The form target answers the binary.

```python
# fetch(file_id, dest) -> (bytes_written, sha256_hex); stdlib only
import hashlib, html, http.cookiejar, os, re, urllib.parse, urllib.request

def fetch(file_id, dest, timeout=20):
    opener = urllib.request.build_opener(
        urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
    opener.addheaders = [("User-Agent", "Mozilla/5.0")]
    url = f"https://drive.google.com/uc?export=download&id={file_id}"
    for _ in range(4):  # at most a few confirm pages
        with opener.open(url, timeout=timeout) as r:
            if "text/html" in r.headers.get("Content-Type", ""):
                page = r.read().decode("utf-8", "replace")
                m = re.search(r'<form[^>]+action="([^"]+)"', page)
                if not m:
                    raise SystemExit("Google Drive returned HTML without a confirm form (quota or sign-in?)")
                fields = dict(re.findall(r'<input[^>]+name="([^"]+)"[^>]+value="([^"]*)"', page))
                url = html.unescape(m.group(1)) + "?" + urllib.parse.urlencode(fields)
                continue
            h, n = hashlib.sha256(), 0
            with open(dest, "wb") as f:
                while chunk := r.read(1 << 20):
                    f.write(chunk); h.update(chunk); n += len(chunk)
            return n, h.hexdigest()
    raise SystemExit("Google Drive confirm page loop")
```

For `runtime/vfi_setup.py` (T2): call it with the id above, compare the digest with the pinned sha256 and the
size with 82,749,822, and stop on mismatch (same shape as `rife_setup.py:168`). Google has no commit-pinned
URL for Drive files; the sha256 is the pin. If Google refuses (quota / sign-in page without a form) the recipe
stops with a message; that is the BiM BLOCKED case of the plan, not something to work around.

### 2.4 A fourth file GIMM-VFI fetches itself: timm ImageNet weights for `twins_svt_large`

URL `https://github.com/rwightman/pytorch-image-models/releases/download/v0.1-vt3p-weights/twins_svt_large-90f6aaa9.pth`
(timm 0.4.12 `timm/models/twins.py:57-58`, read in `venv-main` [K]). Size 397,143,855 B,
sha256 `90f6aaa970af86bdb15111d45bb3a3a4b3dac4a38fd267d08d31402dd540bb80`
(the file is in `%USERPROFILE%\.cache\torch\hub\checkpoints\` on Kamino-3, written 2026-12-17 01:13 during
the bake-off) [K]. See section 5.1 for what it is for and how to avoid the network.

## 3. The three GIMM-VFI compatibility patches (exact text)

Source: `git -C D:\ShiftloomBuild\vfi-bakeoff\repos\GIMM-VFI --no-pager diff --no-color` [K], stat
`configs.py 6`, `module_config.py 6`, `softsplat.py 12` (8 insertions, 16 deletions). The archive files
match the `---` side line for line [L] (same line numbers). T2 applies them as exact-text replacements
after unpacking, with a hard stop when an old text is not found (plan T2).

### 3.1 `src/models/generalizable_INR/configs.py` (lines 12, 24, 45)

| line | old | new |
| --- | --- | --- |
| 12 | `from dataclasses import dataclass` | `from dataclasses import dataclass, field` |
| 24 | `    hyponet: HypoNetConfig = HypoNetConfig()` (class `GIMMConfig`) | `    hyponet: HypoNetConfig = field(default_factory=HypoNetConfig)` |
| 45 | `    hyponet: HypoNetConfig = HypoNetConfig()` (class `GIMMVFIConfig`) | `    hyponet: HypoNetConfig = field(default_factory=HypoNetConfig)` |

Lines 24 and 45 have identical text; the replacement must be applied to both occurrences (2 occurrences,
or anchor on the preceding line `    fwarp_type: str = "linear"` + `    rec_weight: float = 0.1` for 45).

### 3.2 `src/models/generalizable_INR/modules/module_config.py` (lines 12, 37-38)

| line | old | new |
| --- | --- | --- |
| 12 | `from dataclasses import dataclass` | `from dataclasses import dataclass, field` |
| 37 | `    activation: HypoNetActivationConfig = HypoNetActivationConfig()` | `    activation: HypoNetActivationConfig = field(default_factory=HypoNetActivationConfig)` |
| 38 | `    initialization: HypoNetInitConfig = HypoNetInitConfig()` | `    initialization: HypoNetInitConfig = field(default_factory=HypoNetInitConfig)` |

Reason [B]: Python 3.11+ rejects mutable dataclass defaults; the repo targets Python 3.7.

### 3.3 `src/models/generalizable_INR/modules/softsplat.py` (lines 265-266 and 269-277)

Old (lines 264-277):

```python
@cupy.memoize(for_each_device=True)
def cuda_launch(strKey: str):
    if "CUDA_HOME" not in os.environ:
        os.environ["CUDA_HOME"] = cupy.cuda.get_cuda_path()
    # end

    return cupy.cuda.compile_with_cache(
        objCudacache[strKey]["strKernel"],
        tuple(
            [
                "-I " + os.environ["CUDA_HOME"],
                "-I " + os.environ["CUDA_HOME"] + "/include",
            ]
        ),
    ).get_function(objCudacache[strKey]["strFunction"])
```

New:

```python
@cupy.memoize(for_each_device=True)
def cuda_launch(strKey: str):
    if "CUDA_HOME" not in os.environ:
        pass
    # end

    return cupy.RawModule(code=objCudacache[strKey]["strKernel"], options=()).get_function(objCudacache[strKey]["strFunction"])
```

Reason [B]: `cupy.cuda.compile_with_cache` no longer exists in CuPy 14; the kernel source has no `#include`
(checked: `softsplat.py:371-…`, `478-…`, `564-…` are plain `extern "C" __global__` strings), so `RawModule`
compiles through NVRTC without any CUDA header path. The bake-off host has no `nvcc` and no `cl`
(`where.exe` prints "Could not find files", `report.md` "VFIMamba") [K]. BiM-VFI already uses
`cupy.RawModule` (`modules/components/bim_vfi/costvol.py:219-225`) and needs no patch [L][K].

## 4. Minimal source file set and import resolution

Method [L]: static import trace (`ast`) over the archives, following only imports that resolve inside the
archive; every third-party import is listed. Confirmed against the bake-off scripts (`scripts\run_gimm.py`,
`run_bim.py`, `fullres\run_cfg.py`) [K].

### 4.1 GIMM-VFI (inference path: `from models import create_model`)

`sys.path[0] = <source>/gimm/src` (bake-off: `os.chdir(R); sys.path.insert(0, R\src)`, `scripts\run_gimm.py`).

45 Python files (292,285 B in total; 44 found by the trace plus the empty `utils/__init__.py`) [L]:

- `models/__init__.py`, `models/ema.py`
- `models/generalizable_INR/__init__.py` (imports `gimm`, `gimmvfi_f`, `gimmvfi_r`; all three are needed at
  import time), `configs.py`, `gimm.py`, `gimmvfi_f.py`, `gimmvfi_r.py`
- `models/generalizable_INR/modules/`: `__init__.py`, `coord_sampler.py`, `fi_components.py`, `fi_utils.py`,
  `hyponet.py`, `layers.py`, `module_config.py`, `softsplat.py`, `utils.py`
- `models/generalizable_INR/raft/`: `__init__.py`, `corr.py`, `extractor.py`, `raft.py`, `update.py`,
  `utils/__init__.py`, `utils/utils.py`
- `models/generalizable_INR/flowformer/`: `__init__.py`, `configs/submission.py`, `core/__init__.py`,
  `core/position_encoding.py`, `core/utils/__init__.py`, `core/utils/utils.py`,
  `core/FlowFormer/__init__.py`, `common.py`, `encoders.py`,
  `core/FlowFormer/LatentCostFormer/`: `__init__.py` (empty), `attention.py`, `cnn.py`, `convnext.py`,
  `decoder.py`, `encoder.py`, `gma.py`, `gru.py`, `mlpmixer.py`, `transformer.py`, `twins.py`
- `utils/__init__.py` (empty, 0 B; needed so `utils.config` is a package), `utils/config.py`

plus one data file: `configs/gimmvfi/gimmvfi_f_arb.yaml` (992 B).

Not needed and not imported by that path: `src/utils/lpips/**` (incl. `alex.pth`, 6,009 B; only
`trainers/trainer_gimmvfi.py:24,84`, `SNU_FILM_arb.py`, `X4K.py` import it), `src/utils/writer.py`,
`setup.py`, `loss.py`, `frame_utils.py` (cv2), `flow_viz.py`, `dist.py`, `src/datasets/**`, `src/trainers/**`,
`src/optimizer/**`, `src/video_Nx.py` and the other top-level scripts, `demo/**`, `assets/**`,
`flowformer/alt_cuda_corr/**` (needs `nvcc`; only `raft/corr.py:16-20` tries it, inside `try/except`; the
single-direction `CorrBlock.__call__` that would use it, `corr.py:107-119`, is not used by GIMM-VFI: the
model uses `BidirCorrBlock`, `gimmvfi_f.py:23,123`, whose `__call__` at `corr.py:46-85` is pure torch).

How `config.arch` is produced without the training stack (what `create_model` needs): the demo's
`single_setup` (`src/utils/setup.py:105-110`) -> `config_setup` (`src/utils/config.py:108-113`) ->
`load_config` (`config.py:26-31`: `yaml.load(..., Loader=yaml.FullLoader)` -> `OmegaConf.create`) ->
`augment_defaults` (`config.py:61-89`, which calls `GIMMVFIConfig.create` at `configs.py:50-57`).
`utils/setup.py` itself imports `.writer` (`setup.py:20`) -> `torch.utils.tensorboard` (`writer.py:13`), and
`utils/utils.py:22` imports `.writer` too, so importing either drags in `tensorboard` (that is why the bake-off
venv had it). `utils/config.py` imports only `omegaconf`, `easydict`, `yaml` and
`models.generalizable_INR.configs` (`config.py:11-16`). So the worker can load the YAML with
`utils.config.load_config` + `augment_defaults` (or build the same `OmegaConf` itself) and never import
`utils.setup` / `utils.utils`; `InputPadder`'s rule is re-implemented by the worker (section 7.1).
YAML values that matter: `arch.type: gimmvfi_f`, `arch.ema: true`, `arch.modulated_layer_idxs: [1]`,
`arch.coord_range: [-1., 1.]`, `arch.hyponet.*` (`configs/gimmvfi/gimmvfi_f_arb.yaml:7-27`); the
checkpoint keys confirm the `gimmvfi_f` (FlowFormer) variant (section 2.1).

Third-party imports of this path [L]: `torch`, `numpy`, `omegaconf`, `easydict`, `yaml`, `einops`, `timm`,
`loguru`, `yacs`, `scipy`, `cupy`; stdlib incl. `turtle` (`LatentCostFormer/convnext.py:1:
from turtle import forward`, which imports `tkinter`; present in both 3.12.9 runtimes: Shiftloom RIFE venv on
Dathomir [L] and `%LOCALAPPDATA%\ShiftloomPlugins\runtime\python\rife\venv` on Kamino-3 [K], both print
`tkinter imported by turtle: True`). `import timm` (0.4.12) imports `torchvision`, `PIL`, `yaml`, `numpy`
[K]; `import cupy` (14.2.0) imports `cuda.pathfinder` and not `fastrlock` [K].
`softsplat.py:129,151,203` contain the invalid escape `"\("`; under CPython 3.12.9 `compile()` succeeds with
`SyntaxWarning` only [L].

### 4.2 BiM-VFI (inference path: `BiMVFI`)

11 files [L]: `modules/components/bim_vfi/__init__.py`, `arch.py`, `backwarp.py`, `bim_vfi.py`, `bimfn.py`,
`caun.py`, `costvol.py`, `resnet_encoder.py`, `sn.py`; `modules/components/components.py`; `utils/padder.py`.
Third-party imports: `torch`, `cupy` only.

Why stubs are needed: `modules/__init__.py` (`from .models import register, make; from .lr_scheduler import *;
from .optimizer import *`), `modules/components/__init__.py` (`from .components import *; from .bim_vfi import *`)
and `utils/__init__.py` (`from .misc import *`; `utils/misc.py:16,19-21` import `packaging`, `torchvision`,
`torch.distributed`) all pull training code. `bim_vfi.py:11` does `from ..components import register` and
`bim_vfi.py:13` does `from utils.padder import InputPadder`. With the three stub packages of the bake-off
(`scripts\run_bim.py`): `types.ModuleType("modules")`, `("modules.components")`, `("utils")`, each with
`__path__ = [<repo>/modules, <repo>/modules/components, <repo>/utils]` and put into `sys.modules`, then
`sys.modules["modules.components"].register = lambda name: (lambda c: c)` (proven [K]), both lines resolve:
`..components` is the stub module and `register` is its attribute. Without that attribute Python's import
system would fall back to loading the real sibling `modules/components/components.py` (it imports only
`copy`; `components.py:6-10` defines a `register(name)` decorator that stores the class in a dict and
returns it), which also works and is unproven in the bake-off. `utils.padder` loads `utils/padder.py`
through the stub's `__path__` without running `utils/__init__.py`.

Model: `BiMVFI(pyr_level=3, feat_channels=32)` (`bim_vfi.py:18`; `cfgs/bim_vfi_demo.yaml: model.args`), then
`load_state_dict(torch.load(path, map_location="cpu", weights_only=False)["model"])`, `.cuda().eval()`.
Forward swallows extra keyword arguments (`bim_vfi.py:127-128`: `forward(self, img0, img1, time_step,
pyr_level=None, imgt=None, run_with_gt=False, **kwargs)`); `dis0`, `dis1`, `scale_factor`, `ratio`,
`nr_lvl_skipped` passed by the demo (`modules/models/inference_video.py:92-93`) are ignored. `self.training`
must be False and `run_with_gt` False so `imgt` is not needed (`bim_vfi.py:150,158,163`).

## 5. Import-time / construct-time downloads and how to disable them offline

| # | What | Where | Happens on the inference path? | Offline rule |
| --- | --- | --- | --- | --- |
| 1 | ImageNet weights `twins_svt_large-90f6aaa9.pth` (397,143,855 B) from `github.com/rwightman/pytorch-image-models/releases` | `timm.create_model("twins_svt_large", pretrained=pretrained)`, `flowformer/core/FlowFormer/encoders.py:10`, called with `pretrained=self.cfg.pretrain` from `LatentCostFormer/transformer.py:36`; `pretrain = True` in `flowformer/configs/submission.py:31`; timm 0.4.12 `models/factory.py:81` -> `models/helpers.py:160-184` `load_state_dict_from_url(pretrained_url, progress=progress, map_location='cpu')` [K] | **Yes, at construct time of every GIMM model** (`GIMMVFI_F.__init__` -> `initialize_Flowformer()`, `gimmvfi_f.py:37`). It happened on Kamino-3 in the bake-off (file in the torch hub cache, section 2.4) | see 5.1 |
| 2 | FlowFormer checkpoint `pretrained_ckpt/flowformer_sintel.pth` | `flowformer/__init__.py:10` `torch.load(cfg.model, map_location="cpu")`; `cfg.model = "pretrained_ckpt/flowformer_sintel.pth"` (`configs/submission.py:17`), a **relative path resolved against the process working directory** | Yes, at construct time (local file) | see 5.2 |
| 3 | LPIPS: torchvision `alexnet(pretrained=True)` download + local `alex.pth` | `utils/lpips/lpips.py:88,103`, `pretrained_networks.py`; constructed in `trainers/trainer_gimmvfi.py:84` (`LPIPS(net="alex", version="0.1")`) only | No (never imported by the path of 4.1) | never import `trainers` / `utils.lpips` |
| 4 | `torch.hub.load` (repo download), Hugging Face `hf_hub` | none in the inference path; timm's HF branch needs `default_cfg['hf_hub']`, absent for `twins_svt_large` (`helpers.py:179`) [K] | No | nothing to disable |
| 5 | CuPy kernel compilation | `cupy.RawModule(code=...)` at first kernel call (`softsplat.py:263-265`, `costvol.py:219-225`); NVRTC from the pip `nvidia-cuda-nvrtc-cu12` wheel; kernel cache under `~/.cupy/kernel_cache` (`CUPY_CACHE_DIR`) | Yes (local compile, no network) | none needed; T1's warm-up pair does the compile inside the open deadline |

No `nvcc` anywhere on this path; the only `nvcc`-dependent code is the optional `alt_cuda_corr` (section 4.1)
and the plan-excluded VFIMamba.

### 5.1 The twins weights (decision needed before T2; not a blocker for BiM)

What they are for: timm loads them into `context_encoder.svt` first; immediately afterwards
`initialize_Flowformer` loads `flowformer_sintel.pth` with strict `load_state_dict` (`flowformer/__init__.py:16`),
and that checkpoint contains all 74 `module.context_encoder.svt.*` tensors (section 2.1) plus every other
FlowFormer tensor, so the ImageNet values are fully overwritten before the model is ever used.

Options, none of them a change to model code:

- **A. Stage the file into torch's hub cache during `vfi_setup.py` (one-time, sha-pinned).** torch looks for
  `<torch.hub.get_dir()>/checkpoints/<basename of URL>` and skips the download when the file exists
  (torch 2.11.0 `torch/hub.py:879` `model_dir = os.path.join(hub_dir, "checkpoints")`, `:887-888`
  `cached_file = os.path.join(model_dir, filename)` / `if not os.path.exists(cached_file):` [L], same lines in
  venv-main [K]); `check_hash` is False by default (`hub.py:834`) and timm does not pass it, so the staged file
  is not re-hashed by torch; `vfi_setup.py` verifies it itself. `get_dir()` = `<TORCH_HOME>/hub`
  (`hub.py:427-445`), `TORCH_HOME` defaults to `$XDG_CACHE_HOME/torch` or `~/.cache/torch`
  (`hub.py:184-191`). Verified: `torch.hub.get_dir()` is `%USERPROFILE%/.cache/torch/hub` on Kamino-3 (`TORCH_HOME` unset) and
  `D:\ShiftloomBuild\_p1_probe\hub` with `TORCH_HOME=D:\ShiftloomBuild\_p1_probe` [K] (path string only; no
  directory was created). Setting `TORCH_HOME` to a folder inside the staged runtime keeps the 397 MB inside
  the plugin runtime instead of the user's profile, the same way the RIFE runtime owns its folders. Cost:
  +397,143,855 B download once at setup, pin = the sha256 in section 2.4.
- **B. A fourth exact-text patch: `encoders.py:10` `pretrained=pretrained` -> `pretrained=False`.** Zero
  download, and the loaded weights are identical afterwards (argument above). It is outside the plan's
  "only the three compatibility patches", so it is recorded here as an option for the plan owner, not applied.

Either way the worker's offline guard is unaffected (no network at request time).

### 5.2 The relative FlowFormer checkpoint path

`initialize_Flowformer()` reads `pretrained_ckpt/flowformer_sintel.pth` relative to the current directory and
offers no parameter (`flowformer/__init__.py:6-10`). The bake-off ran with `os.chdir(<repo root>)` before
`create_model` (`scripts\run_gimm.py`, `fullres\run_cfg.py`). So the staged layout must be
`<source>/gimm/pretrained_ckpt/flowformer_sintel.pth` (or that folder relative to wherever the worker chdirs)
and the worker changes its working directory to `<source>/gimm` before `create_model`, or stages the file
at that relative path from the worker's working directory. No patch is needed.

## 6. pip closure for `pip install --no-deps` (CPython 3.12.9, x86-64)

Sources: PyPI JSON `requires_dist` and file lists [PyPI] (queries of 2026-12-17), the bake-off venv's
installed distributions with wheel tags [K], `runtime/rife-runtime-lock.txt` [L].
Wheel tags: `py3-none-any` wheels fit any CPython. Binary wheels checked for `cp312` on both platforms.

### 6.1 Lines and provenance

`[R]` = same version already proven in the Shiftloom RIFE runtime (CPython 3.12.9, torch 2.11.0+cu128) on
Windows and Linux; `[K]` = version present in the bake-off venv-main (Windows, CPython 3.11.9) and used by the
models; `U` = wheel exists for CPython 3.12.9 on both platforms but the package has never been executed
under 3.12.9 (T2 proves it).

| Package | Version | Wheel (win_amd64 / manylinux x86_64) for cp312 | Proven | Needed by |
| --- | --- | --- | --- | --- |
| torch | 2.11.0+cu128 (PyTorch index `https://download.pytorch.org/whl/cu128`) | cp312 both (RIFE runtime) | [R] | everything |
| torchvision | 0.26.0+cu128 (same index) | cp312 both (RIFE runtime) | [R][K] | timm (`import timm` imports it) [K] |
| pillow | 13.0.0 | `cp312-cp312-win_amd64`, `cp312-manylinux_2_27_x86_64` [PyPI] | [R][K] | torchvision / timm [K] |
| numpy | 2.4.6 | `cp312-cp312-win_amd64`, `cp312-manylinux_2_27_x86_64.manylinux_2_28_x86_64` [PyPI] | [K] U | cupy 14.2.0 requires `numpy<2.6,>=2.0` [PyPI]; scipy, timm, GIMM code. **Differs from the RIFE lock (1.26.4)**, which cupy 14 forbids |
| scipy | 1.17.1 | `cp312-cp312-win_amd64`, `cp312-manylinux_2_27_x86_64` [PyPI]; requires `numpy<2.7,>=1.26.4` | [K] U | `flowformer/core/utils/utils.py`, `raft/utils/utils.py` (`scipy.interpolate`) |
| PyYAML | 6.0.5 | `cp312-cp312-win_amd64`, `cp312-manylinux_2_17_x86_64` [PyPI] (binary wheels only, no `py3-none-any`) | [K] U | `omegaconf 2.4.0` (`PyYAML>=5.1.0`), `yacs 0.1.8` (`PyYAML`), `utils/config.py:13`, `utils/utils.py:19`, timm [K] |
| cupy-cuda12x | 14.2.0 | `cp312-cp312-win_amd64` (98,780,018 B), `cp312-cp312-manylinux2014_x86_64` (136,111,459 B) [PyPI]; requires `numpy<2.6,>=2.0`, `cuda-pathfinder==1.*,>=1.3.4`; extra `ctk` = `cuda-toolkit[cublas,cudart,cufft,curand,cusolver,cusparse,nvrtc]==12.*`; **no `fastrlock`** (dropped; `import cupy` does not load it [K]) | [K] U | `softsplat.py:6`, `costvol.py:4` |
| cuda-pathfinder | 1.10.0 (win32) / 1.6.0 (linux) | `py3-none-any` [PyPI]; `requires_python >=3.11`; 1.6.0 is the RIFE-lock Linux line (also satisfies cupy `>=1.3.4` and `cuda-bindings 12.9.7`'s `~=1.1`); 1.10.0 is the bake-off Windows line | [K](win) [R](linux) | cupy (finds the pip NVIDIA libraries) [K] |
| cuda-toolkit | 12.9.2.0 (win32) / 12.8.1 (linux) | `py2.py3-none-any`, 2,431 B / 2,283 B: a meta package with no Python code (RECORD holds only dist-info) [K][PyPI]; with `--no-deps` it installs nothing else, the `nvidia-*` lines below are what matters | [K](win) [R](linux) | marker only (listed so the lock equals the bake-off / RIFE closures) |
| nvidia-cublas-cu12 | 12.9.2.10 (win32) / 12.8.4.1 (linux) | `py3-none-win_amd64`, `py3-none-manylinux…x86_64` [PyPI] | [K](win) [R](linux) | cupy cublas |
| nvidia-cuda-nvrtc-cu12 | 12.9.86 (win32) / 12.8.93 (linux) | same [PyPI] | [K](win) [R](linux) | NVRTC (`nvrtc64_120_0.dll`, `nvrtc-builtins64_129.dll`) [K] |
| nvidia-cuda-runtime-cu12 | 12.9.79 (win32) / 12.8.90 (linux) | same [PyPI] | [K](win) [R](linux) | cudart |
| nvidia-cufft-cu12 | 11.4.1.4 (win32) / 11.3.3.83 (linux) | same [PyPI] | [K](win) [R](linux) | cupy cufft |
| nvidia-curand-cu12 | 10.3.10.19 (win32) / 10.3.9.90 (linux) | same [PyPI] | [K](win) [R](linux) | cupy curand |
| nvidia-cusolver-cu12 | 11.7.5.82 (win32) / 11.7.3.90 (linux) | same [PyPI] | [K](win) [R](linux) | cupy cusolver |
| nvidia-cusparse-cu12 | 12.5.10.65 (win32) / 12.5.8.93 (linux) | same [PyPI] | [K](win) [R](linux) | cupy cusparse |
| nvidia-nvjitlink-cu12 | 12.9.86 (win32) / 12.8.93 (linux) | same [PyPI] | [K](win) [R](linux) | cusolver |
| einops | 0.8.2 | `py3-none-any` [PyPI] | [K] U | FlowFormer, `hyponet.py` |
| omegaconf | 2.4.0 | `py3-none-any` [PyPI]; requires only `PyYAML>=5.1.0` (**no `antlr4-python3-runtime`**; the bake-off venv has none) | [K] U | `configs.py:14`, `module_config.py:12`, `hyponet.py`, `utils/config.py:11` |
| easydict | 1.15 | `py3-none-any` [PyPI] | [K] U | `utils/config.py:12`, `utils/utils.py:21` |
| timm | 0.4.12 | `py3-none-any` [PyPI]; requires `torch (>=1.4)`, `torchvision` | [K] U | `encoders.py:3`, `LatentCostFormer/{cnn,decoder,encoder,twins}.py` |
| yacs | 0.1.8 | `py3-none-any` [PyPI]; requires `PyYAML` | [K] U | `flowformer/configs/submission.py:1`. The plan text says `yacs 0.1.6` (the repo's `requirements.txt`); the venv that ran the models has 0.1.8 |
| loguru | 0.8.0 | `py3-none-any` [PyPI]; requires `colorama>=0.3.4; sys_platform == "win32"`, `win32-setctime>=1.0.0; sys_platform == "win32"` | [K] U | `LatentCostFormer/{common,decoder,encoder,transformer}.py`, `core/position_encoding.py` |
| colorama | 0.4.6 | `py2.py3-none-any` [PyPI] | [R](win)[K] | loguru (Windows) |
| win32-setctime | 1.2.1 | `py3-none-any` [PyPI] | [K](win) U | loguru (Windows) |
| filelock, fsspec, Jinja2, MarkupSafe, mpmath, networkx, setuptools, sympy, typing_extensions | 4.2.4, 2026.9.0, 3.1.6, 3.0.3, 1.3.0, 3.7, 78.1.0, 1.14.0, 4.16.0 | as `runtime/rife-runtime-lock.txt`; `MarkupSafe` and `pillow` cp312 both platforms [PyPI]; the rest `py3-none-any` | [R] | torch / torchvision closure. Bake-off had filelock 4.6.1 and networkx 3.6.1 [K]; the RIFE-lock versions are kept because they are the ones proven with torch on both platforms |
| triton (linux only) | 3.6.0 | `cp312-manylinux_2_27_x86_64` [PyPI] | [R] | torch Linux |
| cuda-bindings (linux only) | 12.9.7 | `cp312-manylinux_2_24_x86_64`, `cp312-win_amd64` [PyPI]; requires `cuda-pathfinder~=1.1` | [R] | RIFE-lock Linux closure |
| Linux-only nvidia lines of the RIFE lock | nvidia-cublas 12.8.4.1, cuda-cupti 12.8.90, cuda-nvrtc 12.8.93, cuda-runtime 12.8.90, cudnn 9.19.0.56, cufft 11.3.3.83, cufile 1.13.1.3, curand 10.3.9.90, cusolver 11.7.3.90, cusparse 12.5.8.93, cusparselt 0.7.1, nccl 2.28.9, nvjitlink 12.8.93, nvshmem 3.4.5, nvtx 12.8.90 | `py3-none-manylinux…x86_64` (RIFE runtime) | [R] | torch Linux; the same 12.8 libraries serve cupy on Linux (unproven, 6.4) |

Not needed (present in the bake-off venv only because of the training stack or the bake-off's own tooling):
`tensorboard` and its closure (absl-py, grpcio, protobuf, Markdown, Werkzeug, tensorboard-data-server),
`opencv-python`, `imageio`, `tqdm`, `requests`, `huggingface_hub`, `safetensors`, `gdown`, `PySocks`,
`charset-normalizer`, `idna`, `urllib3`, `certifi`, `packaging`, `truststore`, `anyio`, `click`, `h11`,
`httpcore2`, `httpx2`, `hf-xet`, `soupsieve`, `beautifulsoup4` [K]; and from the repo `requirements.txt`:
`antlr4-python3-runtime` (not required by omegaconf 2.4.0 [PyPI]) and `fastrlock` (not required by
cupy-cuda12x 14.2.0 [PyPI]).

### 6.2 Ready lock text for T2 (`runtime/vfi-runtime-lock.txt`)

```
# Shiftloom VFI runtime lock (GIMM-VFI-F-P + BiM-VFI), CPython 3.12.9, torch from the cu128 index.
# torch/torchvision and their closure: runtime/rife-runtime-lock.txt versions (numpy differs: cupy 14 needs >=2.0).
filelock==4.2.4
fsspec==2026.9.0
Jinja2==3.1.6
MarkupSafe==3.0.3
mpmath==1.3.0
networkx==3.7
numpy==2.4.6
pillow==13.0.0
setuptools==78.1.0
sympy==1.14.0
torch==2.11.0+cu128
torchvision==0.26.0+cu128
typing_extensions==4.16.0
cupy-cuda12x==14.2.0
einops==0.8.2
omegaconf==2.4.0
easydict==1.15
timm==0.4.12
yacs==0.1.8
loguru==0.8.0
PyYAML==6.0.5
scipy==1.17.1
triton==3.6.0 ; sys_platform == "linux"
cuda-bindings==12.9.7 ; sys_platform == "linux"
cuda-pathfinder==1.6.0 ; sys_platform == "linux"
cuda-toolkit==12.8.1 ; sys_platform == "linux"
nvidia-cublas-cu12==12.8.4.1 ; sys_platform == "linux"
nvidia-cuda-cupti-cu12==12.8.90 ; sys_platform == "linux"
nvidia-cuda-nvrtc-cu12==12.8.93 ; sys_platform == "linux"
nvidia-cuda-runtime-cu12==12.8.90 ; sys_platform == "linux"
nvidia-cudnn-cu12==9.19.0.56 ; sys_platform == "linux"
nvidia-cufft-cu12==11.3.3.83 ; sys_platform == "linux"
nvidia-cufile-cu12==1.13.1.3 ; sys_platform == "linux"
nvidia-curand-cu12==10.3.9.90 ; sys_platform == "linux"
nvidia-cusolver-cu12==11.7.3.90 ; sys_platform == "linux"
nvidia-cusparse-cu12==12.5.8.93 ; sys_platform == "linux"
nvidia-cusparselt-cu12==0.7.1 ; sys_platform == "linux"
nvidia-nccl-cu12==2.28.9 ; sys_platform == "linux"
nvidia-nvjitlink-cu12==12.8.93 ; sys_platform == "linux"
nvidia-nvshmem-cu12==3.4.5 ; sys_platform == "linux"
nvidia-nvtx-cu12==12.8.90 ; sys_platform == "linux"
cuda-pathfinder==1.10.0 ; sys_platform == "win32"
cuda-toolkit==12.9.2.0 ; sys_platform == "win32"
nvidia-cublas-cu12==12.9.2.10 ; sys_platform == "win32"
nvidia-cuda-nvrtc-cu12==12.9.86 ; sys_platform == "win32"
nvidia-cuda-runtime-cu12==12.9.79 ; sys_platform == "win32"
nvidia-cufft-cu12==11.4.1.4 ; sys_platform == "win32"
nvidia-curand-cu12==10.3.10.19 ; sys_platform == "win32"
nvidia-cusolver-cu12==11.7.5.82 ; sys_platform == "win32"
nvidia-cusparse-cu12==12.5.10.65 ; sys_platform == "win32"
nvidia-nvjitlink-cu12==12.9.86 ; sys_platform == "win32"
colorama==0.4.6 ; sys_platform == "win32"
win32-setctime==1.2.1 ; sys_platform == "win32"
```

Install command, same as `runtime/rife_setup.py:260`: `python -I -m pip install --no-deps --extra-index-url
https://download.pytorch.org/whl/cu128 -r runtime/vfi-runtime-lock.txt`. On Windows torch bundles its CUDA
DLLs in `torch\lib`, so the eight Windows `nvidia-*` lines are there for CuPy only (the RIFE lock has none);
on Linux the `nvidia-*` 12.8 lines are torch's own (RIFE lock) and are what CuPy finds too.

### 6.3 Differences against facts in the plan text

- `yacs 0.1.6` (plan) vs **0.1.8** in the venv that ran the models [K]; 0.1.8 is `py3-none-any` [PyPI].
- `networkx 3.6.1`, `filelock 4.6.1`, `cuda-pathfinder 1.10.0` in the bake-off venv vs 3.7, 4.2.4, 1.6.0 in
  the RIFE lock (Linux proven). The lock above keeps the RIFE-lock versions for torch's closure.
- `numpy 2.4.6` (bake-off) vs `1.26.4` in the RIFE lock: the VFI runtime must use 2.4.6 (cupy 14.2.0 requires
  `numpy>=2.0`). It is a separate venv (`python/vfi`), so the RIFE runtime is untouched.

### 6.4 Not proven (wheel exists, never executed); T2 proves them

- Under CPython 3.12.9 on either platform: `cupy-cuda12x 14.2.0`, `numpy 2.4.6`, `scipy 1.17.1`,
  `PyYAML 6.0.5`, `einops 0.8.2`, `omegaconf 2.4.0`, `easydict 1.15`, `timm 0.4.12`, `yacs 0.1.8`,
  `loguru 0.8.0`, `win32-setctime 1.2.1` (win), `cuda-pathfinder 1.10.0` (win), `cuda-toolkit 12.9.2.0` (win)
  and the eight Windows `nvidia-*` 12.9 wheels. All were proven by the bake-off only on Windows with
  CPython 3.11.9.
- On Linux: every cupy-related line (CuPy 14.2.0 with the pip 12.8 libraries through cuda-pathfinder, the
  NVRTC compile of the softsplat / costvol kernels, `manylinux2014_x86_64` import) and `numpy 2.4.6` with
  torch 2.11.0 (RIFE Linux used numpy 1.26.4). This is the plan's open unknown 3.

## 7. Arbitrary t, padding and input range

### 7.1 GIMM-VFI (ds_factor 0.5, fp32, fixed)

- **Call** (demo `src/video_Nx.py:152-182`, bake-off `scripts\run_gimm.py`): inputs are `float32` tensors
  `(1, 3, H, W)` in **[0, 1]** (`video_Nx.py:46-50` loads PNG as `/255.0`), stacked as
  `xs = torch.cat((I0.unsqueeze(2), I2.unsqueeze(2)), dim=2)` -> `(1, 3, 2, H, W)`. Inside, the flow
  estimator receives `255 * img_xs` (`gimmvfi_f.py:327`) and maps to [-1, 1] itself
  (`LatentCostFormer/transformer.py:49-50`); the synthesis branch maps `2 * img_xs - 1`
  (`gimmvfi_f.py:212-213`); the output `imgt_pred` is clamped to [0, 1] (`gimmvfi_f.py:288`).
- **t**: `forward(self, img_xs, coord=None, t=None, ds_factor=None)` (`gimmvfi_f.py:304`). `t` is a list
  with one `(1,)` tensor per wanted frame, and `coord` a list of `(coords, None)` of the same length, built by
  `model.sample_coord_input(batch_size, (H, W), [t], device=..., upsample_ratio=ds_factor)`
  (`gimmvfi_f.py:405-419` -> `CoordSampler3D.shape2coordinate`, `coord_sampler.py:21-43`: a
  `(B, 1, H*ds, W*ds, 3)` grid whose first channel is `t`, spatial channels in `coord_range` [-1, 1]).
  The first coordinate must equal `t` (assertion `gimmvfi_f.py:180`). `t` is used continuously:
  soft-splatting flows `flow01 * t`, `flow10 * (1 - t)` (`gimmvfi_f.py:156-167`), `flow_t * (-t)` /
  `flow_t * (1 - t)` (`:221-222`), and the correlation lookup divides by `t` and `1 - t` (`:474-475`), so
  **t must be inside the open interval (0, 1)**. Example for t = 0.25: `ts = [0.25 * torch.ones(1, device=dev)]`,
  `ci = [(model.sample_coord_input(1, xs.shape[-2:], [0.25], device=dev, upsample_ratio=0.5), None)]`,
  `out = model(xs, ci, t=ts, ds_factor=0.5)`; the image is `out["imgt_pred"][0]` of shape `(1, 3, H, W)`
  (padded size), then unpadded. The demo's `[1/N*i]` + `i/N` pair is the same thing (`video_Nx.py:164-181`).
- **Padding**: the caller pads both frames to a multiple of **32** with `InputPadder(I0.shape, 32)`
  (`video_Nx.py:152-153`; class at `src/utils/utils.py:156-185`): `F.pad(..., [pad_wd//2, pad_wd - pad_wd//2,
  pad_ht//2, pad_ht - pad_ht//2], mode="replicate")`, `unpad` crops the same amounts. 1920x1080 ->
  1920x1088 (pad 4 px top and bottom; bake-off `gimm_ds05.log` prints `(1, 3, 2, 1088, 1920)`).
- **`ds_factor` and the downsampled flow input**: `ds_factor` is the `forward` argument
  (`gimmvfi_f.py:304,309`); the demo passes the `--ds-factor` command-line value (`video_Nx.py:31,162,181`);
  the README calls it `DS_SCALE` and recommends 0.5 for 2K (`README.md:87-96`). With `ds_factor` not None,
  `forward` keeps `full_size_img = img_xs.clone()` and resizes each frame with
  `resize(img, scale_factor=ds_factor)` = `F.interpolate(..., mode="bilinear", align_corners=False)`
  (`gimmvfi_f.py:310-317`, `fi_utils.py:67-70`), so the whole network runs on the half-size frames and the
  synthesis is upsampled to the full size at the end (`gimmvfi_f.py:274-283`, `inv = img1.shape[2] /
  flowt0_1.shape[2]` = exactly 2.0 for 1088 -> 544). **There is no padding of the downsampled image**: the
  half of a multiple of 32 is a multiple of 16, so every internal floor division is exact: the FlowFormer
  patch embedding pads only to a multiple of 8 right/bottom (`LatentCostFormer/encoder.py:72-73`), the timm
  twins `PatchEmbed` floors `(H // 4, W // 4)` (`timm/models/twins.py:258-265` [K]) and the coordinate grid
  is `H // 8, W // 8` (`transformer.py:40-42`); 1088 -> 544 = 34 x 16 and 1920 -> 960 = 60 x 16. The
  coordinate sampler uses `int(size * upsample_ratio)` (`coord_sampler.py:35`) with the full size, which
  equals `floor(size * 0.5)` from `F.interpolate`. A non-multiple-of-32 input would break those floors; the
  rule for T1 is: pad to 32 with replicate mode as above, call with `ds_factor=0.5`, unpad the output.
- fp32: the bake-off `gimm_ds05.log` row is fp32, no autocast (`fullres\run_cfg.py` only autocasts when
  `DTYPE=fp16|bf16`). No memory/slicing patch exists or is needed for this setting (plan decision).

### 7.2 BiM-VFI

- **Call** (`bim_vfi.py:127-128`): `model(img0=I0, img1=I1, time_step=t, pyr_level=L)` with `img0`, `img1`
  `(1, 3, H, W)` float32 in **[0, 1]** (demo `inference_video.py:61` `/255.0`); the model normalises both
  with their common mean and standard deviation inside `forward` (`bim_vfi.py:148-157`), and de-normalises the
  result (`:209`). Output `results_dict["imgt_pred"]` `(1, 3, H, W)`, already unpadded (`:224`); the demo
  clamps it with `torch.clip(..., 0, 1)` (`inference_video.py:96`).
- **t**: `time_step` is any scalar (tensor or float) in (0, 1); it becomes the uniform bidirectional motion
  ratio `r = ones * time_period` with `phi = [cos(pi), sin(pi)]` (`bim_vfi.py:100-104`), passed at every
  pyramid level (`:202-203`). The demo builds `torch.arange(1, ratio).view(ratio-1, 1, 1, 1) / ratio`
  (`inference_video.py:54`); the bake-off used `torch.arange(1, 2).view(1, 1, 1, 1) / 2` = 0.5.
- **Padding**: inside `forward`: `InputPadder(img0.shape, divisor=int(2 ** (pyr_level + 1)))` (`bim_vfi.py:145`)
  with `utils/padder.py:7-11` padding **right and bottom only** with zeros (`mode='constant'`), and
  `padder.unpad(...)` at `:224`. The caller pads nothing. `pyr_level` comes from the `forward` argument or
  the constructor (`:129`, constructor default 3 = `cfgs/bim_vfi_demo.yaml`); divisor 16 for 3 (1080 ->
  1088). The demo chooses `pyr_level` by height: 7 for h >= 2160, 6 for h >= 1080, else 5
  (`inference_video.py:67-77`) and passes it to `forward`; its `scale_factor` (0.25 / 0.5 / 1) is ignored by
  the model (swallowed by `**kwargs`), which is why the bake-off ran full resolution at `pyr_level` 6
  (divisor 128: 1080 -> 1152, 1920 and 3840 unchanged). Whatever `pyr_level` T1 passes, no caller-side
  padding is needed.

## 8. What the worker must not do (collected)

- Import `utils.setup`, `utils.utils`, `trainers`, `utils.lpips` (tensorboard / torchvision-download paths).
- Import `modules`, `modules.components`, `utils` as real packages for BiM (training stack, `packaging`,
  `torch.distributed`); use the three stub modules of 4.2.
- Construct `GIMMVFI_F` without either the twins file staged in torch's hub cache or the one-line
  `pretrained=False` (section 5.1); rely on network at request time.
- Run `create_model` from a working directory where `pretrained_ckpt/flowformer_sintel.pth` is not
  reachable (section 5.2).
- Pass t = 0 or t = 1 to GIMM (division by zero in the correlation lookup).

## 9. Evidence commands (all read-only, each under 60 s)

- Kamino-3: `p1-list.ps1` (tree, HEADs, status, python version), `p1-diff.ps1` (`git diff`), `p1-dump.ps1`
  (`report.md`, logs, scripts, fullres scripts, weight names/sizes), `p1-pip.ps1` (installed distributions
  with wheel tags, `cupy.cuda.get_cuda_path()` = None, torch/cuda), `p1-env.ps1` (rife runtime 3.12.9 turtle
  check, torch hub cache listing, weight hashes, HF metadata, site-packages NVIDIA headers/DLLs),
  `p1-ck.ps1` (twins file hash, `torch.hub.get_dir()`, dist-info RECORDs), `p1-timm.ps1` (timm 0.4.12
  source lines), `p1-imp.ps1` (timm/cupy import side effects, torch `hub.py` lines, `get_dir()` with and
  without `TORCH_HOME`); plus one read-only `python -I -` stdin script listing checkpoint key structure
  (`torch.load`, `weights_only` True and False).
- Dathomir: `curl` of the four archives and the HF `HEAD`s, the one `bim_vfi.pth` download (2.3), PyPI JSON
  queries (`pypi.py`), static import trace (`imports.py`), `torch/hub.py` lines and `compile()` check with
  the RIFE venv's CPython 3.12.9.

## 10. Helper files left on Kamino-3 (not deleted, as instructed)

`D:\ShiftloomBuild\p1-list.ps1`, `p1-diff.ps1`, `p1-dump.ps1`, `p1-pip.ps1`, `p1-env.ps1`, `p1-ck.ps1`,
`p1-timm.ps1`, `p1-imp.ps1`. Nothing else was written on Kamino-3; `D:\ShiftloomBuild\vfi-bakeoff\` and
`fullres\` were read only. Local scratch: `/tmp/claude-1000/p1/` (downloads removed after hashing).
