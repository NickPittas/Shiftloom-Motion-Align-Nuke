#!/usr/bin/env python3
"""One-time, user-initiated staging of the pinned GIMM-VFI + BiM-VFI runtime for Shiftloom (VFI engines, T2).

Run only by the explicit plug-in setup command (``setup.py vfi``), never by inference. Network is used here
only, and only for the EXACT pinned artifacts (docs/notes/vfi-engines-pins.md):

* GIMM-VFI  GSeanCDAT/GIMM-VFI @ dbc56449994a3c2e045d46fd46bed570239913f8 (zip, sha256 pinned)
* BiM-VFI   KAIST-VICLab/BiM-VFI @ df79cbcad4214d48911040def459174d0a4c9791 (zip, sha256 pinned)
* weights   gimmvfi_f_arb_lpips.pt and flowformer_sintel.pth from Hugging Face GSean/GIMM-VFI @
            ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1; bim_vfi.pth from the BiM-VFI README's Google Drive
            file (sha256 pinned; the digest is the only pin Drive offers).
* python    runtime/vfi-runtime-lock.txt (exact versions, ``pip install --no-deps``; CPython 3.12.9).

From each archive only an exact allowlist of files is unpacked (45 GIMM files, 11 BiM files), then exact-text
patches are applied with a hard stop when an old text is not found: four for GIMM (three compatibility edits
and ``pretrained=False`` for the twins ImageNet weights, which FlowFormer's checkpoint overwrites anyway) and
the tiled final-level synthesis for BiM. Nothing is downloaded at load or render time.

Layout written atomically (staged next to the target, renamed on success):

    <root>/venv/
    <root>/source/gimm/{src/..., configs/gimmvfi/gimmvfi_f_arb.yaml, pretrained_ckpt/{gimmvfi_f_arb_lpips.pt,flowformer_sintel.pth}}
    <root>/source/bim/{modules/components/..., utils/padder.py, pretrained/bim_vfi.pth}
    <root>/runtime-lock.txt  exact ``pip freeze`` of the venv
    <root>/manifest.json     schema shiftloom-vfi-runtime-1 (see framerepair/vfi_worker.py)

Progress is one JSON object per line on stdout like rife_setup.py: {"stage", "message", "fraction", "done", "total"}.
"""
import hashlib
import html
import http.cookiejar
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import urllib.parse
import urllib.request
import uuid
import zipfile

HF = "https://huggingface.co"
HF_REV = "ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1"
GIMM_COMMIT = "dbc56449994a3c2e045d46fd46bed570239913f8"
BIM_COMMIT = "df79cbcad4214d48911040def459174d0a4c9791"
GIMM_ZIP = ("https://codeload.github.com/GSeanCDAT/GIMM-VFI/zip/" + GIMM_COMMIT, 102059615,
            "0480f0281bd29d6eaa2a0afdee78a12298bb4c2d0dc44780c2809187ee23ed77", "GIMM-VFI-" + GIMM_COMMIT + "/")
BIM_ZIP = ("https://codeload.github.com/KAIST-VICLab/BiM-VFI/zip/" + BIM_COMMIT, 18070452,
           "68c1fe3139f4c831f8c7327d881b53cba9a894c1c8c7dda9547cc0cc6bc90a50", "BiM-VFI-" + BIM_COMMIT + "/")
GIMM_CKPT = (f"{HF}/GSean/GIMM-VFI/resolve/{HF_REV}/gimmvfi_f_arb_lpips.pt", 122823503,
             "f2d52a1424d857a921e56fb82d9312ec27d58bbcbd58a7c3534593b9e6157858")
FLOWFORMER = (f"{HF}/GSean/GIMM-VFI/resolve/{HF_REV}/flowformer_sintel.pth", 65066969,
              "a7ae0cf958312bea17a0b01fe95b34a4fe3ff0c937d0dee3afeec872bd506ac8")
BIM_DRIVE_ID = "18Wre7XyRtu_wtFRzcsit6oNfHiFRt9vC"
BIM_CKPT = (82749822, "510cbcb07a7f8fcb17b4da241bbee2a6e20a8eb9bb423cf4df4815b7cd6d1cc0")

HERE = os.path.dirname(os.path.realpath(__file__))
LOCK = os.path.join(HERE, "vfi-runtime-lock.txt")
INDEX = "https://download.pytorch.org/whl/cu128"

GIMM_CONFIG = "configs/gimmvfi/gimmvfi_f_arb.yaml"
# Exact allowlist, relative to the archive root (45 files, 292285 bytes) plus the one config file.
GIMM_FILES = [
    "src/models/__init__.py",
    "src/models/ema.py",
    "src/models/generalizable_INR/__init__.py",
    "src/models/generalizable_INR/configs.py",
    "src/models/generalizable_INR/flowformer/__init__.py",
    "src/models/generalizable_INR/flowformer/configs/submission.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/__init__.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/attention.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/cnn.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/convnext.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/decoder.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/encoder.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/gma.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/gru.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/mlpmixer.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/transformer.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/LatentCostFormer/twins.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/__init__.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/common.py",
    "src/models/generalizable_INR/flowformer/core/FlowFormer/encoders.py",
    "src/models/generalizable_INR/flowformer/core/__init__.py",
    "src/models/generalizable_INR/flowformer/core/position_encoding.py",
    "src/models/generalizable_INR/flowformer/core/utils/__init__.py",
    "src/models/generalizable_INR/flowformer/core/utils/utils.py",
    "src/models/generalizable_INR/gimm.py",
    "src/models/generalizable_INR/gimmvfi_f.py",
    "src/models/generalizable_INR/gimmvfi_r.py",
    "src/models/generalizable_INR/modules/__init__.py",
    "src/models/generalizable_INR/modules/coord_sampler.py",
    "src/models/generalizable_INR/modules/fi_components.py",
    "src/models/generalizable_INR/modules/fi_utils.py",
    "src/models/generalizable_INR/modules/hyponet.py",
    "src/models/generalizable_INR/modules/layers.py",
    "src/models/generalizable_INR/modules/module_config.py",
    "src/models/generalizable_INR/modules/softsplat.py",
    "src/models/generalizable_INR/modules/utils.py",
    "src/models/generalizable_INR/raft/__init__.py",
    "src/models/generalizable_INR/raft/corr.py",
    "src/models/generalizable_INR/raft/extractor.py",
    "src/models/generalizable_INR/raft/raft.py",
    "src/models/generalizable_INR/raft/update.py",
    "src/models/generalizable_INR/raft/utils/__init__.py",
    "src/models/generalizable_INR/raft/utils/utils.py",
    "src/utils/__init__.py",
    "src/utils/config.py",
]
# 11 files: the BiMVFI model package, its component registry module and the padder.
BIM_FILES = [
    "modules/components/bim_vfi/__init__.py",
    "modules/components/bim_vfi/arch.py",
    "modules/components/bim_vfi/backwarp.py",
    "modules/components/bim_vfi/bim_vfi.py",
    "modules/components/bim_vfi/bimfn.py",
    "modules/components/bim_vfi/caun.py",
    "modules/components/bim_vfi/costvol.py",
    "modules/components/bim_vfi/resnet_encoder.py",
    "modules/components/bim_vfi/sn.py",
    "modules/components/components.py",
    "utils/padder.py",
]

_GIMM_CONFIGS = "src/models/generalizable_INR/configs.py"
_GIMM_MODCFG = "src/models/generalizable_INR/modules/module_config.py"
_GIMM_SOFTSPLAT = "src/models/generalizable_INR/modules/softsplat.py"
_GIMM_ENCODERS = "src/models/generalizable_INR/flowformer/core/FlowFormer/encoders.py"
_BIM_SN = "modules/components/bim_vfi/sn.py"
_BIM_MODEL = "modules/components/bim_vfi/bim_vfi.py"

_SOFTSPLAT_OLD = '''    return cupy.cuda.compile_with_cache(
        objCudacache[strKey]["strKernel"],
        tuple(
            [
                "-I " + os.environ["CUDA_HOME"],
                "-I " + os.environ["CUDA_HOME"] + "/include",
            ]
        ),
    ).get_function(objCudacache[strKey]["strFunction"])'''
_SOFTSPLAT_NEW = '''    return cupy.RawModule(code=objCudacache[strKey]["strKernel"], options=()).get_function(objCudacache[strKey]["strFunction"])'''

# BiM tiled final-level synthesis (D5b, docs/notes/vfi-bim-tiled-synthesis.diff, repo-relative).
_SN_OLD = "    def forward(self, i0, i1, c0_pyr, c1_pyr, bi_flow_pyr, occ):"
_SN_NEW = r'''    # --- tiled final-level synthesis (measurement copy) ---
    # tile_cfg = (tiles_y, tiles_x, overlap_px, guard_px), set by the runner. None = original untiled behaviour.
    # All warps (grid_sample over the whole frame) stay full-frame so they are identical to the untiled run;
    # only the convolution stack, which is the memory peak, runs per overlapping tile. Weights in the overlaps
    # form a linear ramp centred on each cut, zero/one outside a ramp of half-width (overlap/2 - guard), where
    # guard >= the stack's receptive-field radius (~32 px), so contaminated tile borders get weight 0.
    tile_cfg = None

    def _convs(self, input_feat, wc0_0, wc1_0, wc0_1, wc1_1, wc0_2, wc1_2):
        s0 = self.conv_down1(input_feat)
        s1 = self.conv_down2(torch.cat((s0, wc0_0, wc1_0), 1))
        s2 = self.conv_down3(torch.cat((s1, wc0_1, wc1_1), 1))
        x = self.conv_up1(torch.cat((s2, wc0_2, wc1_2), 1))
        x = self.conv_up2(torch.cat((x, s1), 1))
        x = self.conv_up3(torch.cat((x, s0), 1))
        return self.conv_out(x)

    @staticmethod
    def _axis_tiles(L, n, ov, guard):
        # cuts at multiples of 8; tile k spans [c_k - ov/2, c_k+1 + ov/2] clipped; returns [(a, b, weight_vector)]
        h = ov // 2; g = h - guard
        assert g >= 0 and L % 8 == 0
        cuts = [0] + [int(round(k * L / n / 8.0)) * 8 for k in range(1, n)] + [L]
        def ramp(x, c):  # 0 left of c-g, 1 right of c+g
            return ((x + 0.5 - (c - g)) / max(2.0 * g, 1e-6)).clamp(0, 1)
        x = torch.arange(L, dtype=torch.float32)
        out = []
        for k in range(n):
            a = max(cuts[k] - h, 0); b = min(cuts[k + 1] + h, L)
            w = torch.ones(L)
            if k > 0: w = w * ramp(x, cuts[k])
            if k < n - 1: w = w * (1 - ramp(x, cuts[k + 1]))
            out.append((a, b, w[a:b]))
        return out

    def forward_tiled(self, i0, i1, c0_pyr, c1_pyr, bi_flow_pyr, occ):
        ty, tx, ov, guard = self.tile_cfg
        warped_img0, warped_img1, wc0_0, wc1_0 = self.get_warped_representations(
            bi_flow_pyr[0], c0_pyr[0], c1_pyr[0], i0, i1)
        wc0_1, wc1_1 = self.get_warped_representations(bi_flow_pyr[1], c0_pyr[1], c1_pyr[1], None, None)
        wc0_2, wc1_2 = self.get_warped_representations(bi_flow_pyr[2], c0_pyr[2], c1_pyr[2], None, None)
        input_feat = torch.cat((warped_img0, warped_img1, occ), 1)
        N, _, H, W = input_feat.shape
        refine = torch.zeros((N, 4, H, W), device=input_feat.device, dtype=input_feat.dtype)
        for (y0, y1, wy) in self._axis_tiles(H, ty, ov, guard):
            for (x0, x1, wx) in self._axis_tiles(W, tx, ov, guard):
                r = self._convs(
                    input_feat[..., y0:y1, x0:x1],
                    wc0_0[..., y0:y1, x0:x1], wc1_0[..., y0:y1, x0:x1],
                    wc0_1[..., y0 // 2:y1 // 2, x0 // 2:x1 // 2], wc1_1[..., y0 // 2:y1 // 2, x0 // 2:x1 // 2],
                    wc0_2[..., y0 // 4:y1 // 4, x0 // 4:x1 // 4], wc1_2[..., y0 // 4:y1 // 4, x0 // 4:x1 // 4])
                w = (wy.to(r.device)[:, None] * wx.to(r.device)[None, :])[None, None].to(r.dtype)
                refine[..., y0:y1, x0:x1] += r * w
                del r, w
        return warped_img0, warped_img1, refine

    def forward(self, i0, i1, c0_pyr, c1_pyr, bi_flow_pyr, occ, final_level=False):
        if final_level and self.tile_cfg is not None:
            warped_img0, warped_img1, refine = self.forward_tiled(i0, i1, c0_pyr, c1_pyr, bi_flow_pyr, occ)
            refine_res = refine[:, :3]
            occ_res = refine[:, 3:]
            occ_out = occ + occ_res
            blending_mask = torch.sigmoid(occ_out)
            merged_img = (warped_img0 * blending_mask + warped_img1 * (1 - blending_mask)) + refine_res
            extra_dict = {"refine_res": refine_res, "refine_mask": occ_out, "warped_img0": warped_img0,
                          "warped_img1": warped_img1, "merged_img": merged_img}
            return merged_img, occ_out, extra_dict'''

# (relative path, old text, new text, expected occurrence count). A missing old text is a hard stop.
GIMM_PATCHES = [
    (_GIMM_CONFIGS, "from dataclasses import dataclass\n", "from dataclasses import dataclass, field\n", 1),
    (_GIMM_CONFIGS, "    hyponet: HypoNetConfig = HypoNetConfig()",
     "    hyponet: HypoNetConfig = field(default_factory=HypoNetConfig)", 2),
    (_GIMM_MODCFG, "from dataclasses import dataclass\n", "from dataclasses import dataclass, field\n", 1),
    (_GIMM_MODCFG, "    activation: HypoNetActivationConfig = HypoNetActivationConfig()",
     "    activation: HypoNetActivationConfig = field(default_factory=HypoNetActivationConfig)", 1),
    (_GIMM_MODCFG, "    initialization: HypoNetInitConfig = HypoNetInitConfig()",
     "    initialization: HypoNetInitConfig = field(default_factory=HypoNetInitConfig)", 1),
    (_GIMM_SOFTSPLAT, _SOFTSPLAT_OLD, _SOFTSPLAT_NEW, 1),
    (_GIMM_SOFTSPLAT, '''        os.environ["CUDA_HOME"] = cupy.cuda.get_cuda_path()''', "        pass", 1),
    (_GIMM_ENCODERS, 'timm.create_model("twins_svt_large", pretrained=pretrained)',
     'timm.create_model("twins_svt_large", pretrained=False)', 1),
]
BIM_PATCHES = [
    (_BIM_SN, _SN_OLD, _SN_NEW, 1),
    (_BIM_MODEL, "    def forward_one_lvl(self, img0, img1, last_flow, last_occ, teacher_input_dict=None, time_period=0.5):",
     "    def forward_one_lvl(self, img0, img1, last_flow, last_occ, teacher_input_dict=None, time_period=0.5, final_level=False):", 1),
    (_BIM_MODEL, "        interp_img, occ, extra_dict = self.sn(\n            img0, img1, cfeat0_pyr, cfeat1_pyr, bi_flow_pyr, occ)",
     "        interp_img, occ, extra_dict = self.sn(\n            img0, img1, cfeat0_pyr, cfeat1_pyr, bi_flow_pyr, occ, final_level=final_level)", 1),
    (_BIM_MODEL, "img0_this_lvl, img1_this_lvl, last_flow, last_occ, teacher_input_dict, time_step)",
     "img0_this_lvl, img1_this_lvl, last_flow, last_occ, teacher_input_dict, time_step, final_level=(level == 0))", 1),
]

ATTRIBUTION = (
    f"GIMM-VFI (GSeanCDAT/GIMM-VFI @ {GIMM_COMMIT}) and BiM-VFI (KAIST-VICLab/BiM-VFI @ {BIM_COMMIT}) "
    f"with weights from Hugging Face GSean/GIMM-VFI @ {HF_REV} and the BiM-VFI README's Google Drive file."
)


def _tls():
    # The app's private interpreter ships no CA store; pip carries a certificate bundle of its own.
    try:
        from pip._vendor import certifi
        return ssl.create_default_context(cafile=certifi.where())
    except Exception:
        return ssl.create_default_context()


def venv_python(venv):
    return os.path.join(venv, "Scripts", "python.exe") if os.name == "nt" else os.path.join(venv, "bin", "python")


STAGES = ("archives", "weights", "code", "venv", "packages", "verify", "lock")
_DONE = 0  # stages completed so far; events inside a stage never change it


def say(stage, message, fraction=None):
    """One progress line; ``done`` counts completed work stages (start-of-next convention, as rife_setup.py)."""
    global _DONE
    if stage == "done":
        done = len(STAGES)
    elif stage in STAGES:
        _DONE = max(_DONE, STAGES.index(stage))
        done = _DONE
    else:
        done = _DONE
    print(json.dumps({"stage": stage, "message": message, "fraction": fraction,
                      "done": done, "total": len(STAGES)}), flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def tree_sha256(root):
    h = hashlib.sha256()
    for base, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        for name in sorted(files):
            if name.endswith(".pyc"):
                continue
            p = os.path.join(base, name)
            if os.path.islink(p):
                raise SystemExit("symbolic link in staged source")
            h.update(os.path.relpath(p, root).replace(os.sep, "/").encode() + b"\0" + sha256_file(p).encode() + b"\n")
    return h.hexdigest()


def _copy_stream(r, dest, stage, name, expect_sha, expect_bytes):
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    total = int(r.headers.get("Content-Length") or 0)
    h = hashlib.sha256()
    done = 0
    last = 0.0
    say(stage, f"Downloading {name}", 0.0)
    with open(dest, "wb") as f:
        while True:
            b = r.read(1 << 20)
            if not b:
                break
            f.write(b)
            h.update(b)
            done += len(b)
            if total and done / total - last >= 0.01:
                last = done / total
                say(stage, f"Downloading {name}", last)
    if done != expect_bytes:
        raise SystemExit(f"{name}: {done} bytes, expected {expect_bytes}")
    if h.hexdigest() != expect_sha:
        raise SystemExit(f"{name}: SHA-256 {h.hexdigest()} is not the pinned {expect_sha}")


def download(url, dest, stage, expect_bytes, expect_sha):
    req = urllib.request.Request(url, headers={"User-Agent": "shiftloom-setup"})
    with urllib.request.urlopen(req, timeout=60, context=_tls()) as r:
        _copy_stream(r, dest, stage, os.path.basename(dest), expect_sha, expect_bytes)


def download_drive(file_id, dest, stage, expect_bytes, expect_sha):
    """Google Drive confirm-page recipe (pins section 2.3); the sha256 is the pin, Drive has no revision URL."""
    opener = urllib.request.build_opener(
        urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()),
        urllib.request.HTTPSHandler(context=_tls()))
    opener.addheaders = [("User-Agent", "Mozilla/5.0")]
    url = f"https://drive.google.com/uc?export=download&id={file_id}"
    for _ in range(4):  # at most a few confirm pages
        with opener.open(url, timeout=60) as r:
            if "text/html" in r.headers.get("Content-Type", ""):
                page = r.read().decode("utf-8", "replace")
                m = re.search(r'<form[^>]+action="([^"]+)"', page)
                if not m:
                    raise SystemExit("Google Drive returned HTML without a confirm form (quota or sign-in?)")
                fields = dict(re.findall(r'<input[^>]+name="([^"]+)"[^>]+value="([^"]*)"', page))
                url = html.unescape(m.group(1)) + "?" + urllib.parse.urlencode(fields)
                continue
            _copy_stream(r, dest, stage, os.path.basename(dest), expect_sha, expect_bytes)
            return
    raise SystemExit("Google Drive confirm page loop")


def extract(archive, prefix, files, dest):
    """Unpack only the allowlisted members (exact names, regular files, no traversal) under ``dest``."""
    with zipfile.ZipFile(archive) as z:
        for rel in files:
            member = prefix + rel
            try:
                info = z.getinfo(member)
            except KeyError:
                raise SystemExit(f"the archive does not hold {member}")
            mode = (info.external_attr >> 16) & 0o170000
            if info.is_dir() or mode == 0o120000:
                raise SystemExit(f"refusing archive member {member}")
            out = os.path.join(dest, *rel.split("/"))
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with z.open(member) as s, open(out, "wb") as f:
                shutil.copyfileobj(s, f)


def patch(root, table):
    """Exact-text replacements; an old text that is not found the expected number of times is a hard stop."""
    for rel, old, new, count in table:
        path = os.path.join(root, *rel.split("/"))
        with open(path, "rb") as f:
            text = f.read().decode("utf-8")
        if "\r" in text:
            raise SystemExit(f"{rel}: unexpected CR in the pinned source")
        if text.count(old) != count:
            raise SystemExit(f"{rel}: patch text found {text.count(old)} times, expected {count}")
        with open(path, "wb") as f:
            f.write(text.replace(old, new).encode("utf-8"))
        say("code", f"Patched {rel}")


_CHILD = None


def _stop_child(*_):
    """Cancel (SIGTERM / CTRL_BREAK): stop the running pip/venv child and wait for it, then exit."""
    child = _CHILD
    if child is not None and child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=10)
        except Exception:
            child.kill()
            child.wait()
    os._exit(1)


def run(cmd, stage, env=None):
    global _CHILD
    say(stage, " ".join(os.path.basename(c) for c in cmd[:4] if "\n" not in c))
    _CHILD = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    try:
        out, _ = _CHILD.communicate()
    finally:
        rc = _CHILD.returncode
        _CHILD = None
    if rc != 0:
        raise SystemExit(f"{stage} failed: {out[-1500:]}")
    return out


VERIFY = r'''
import os, sys, types
gimm, bim = sys.argv[1], sys.argv[2]
import torch, torchvision, numpy, cupy, timm, omegaconf, einops, easydict, yacs, loguru, scipy, yaml
sys.path.insert(0, os.path.join(gimm, "src"))
from models import create_model
from utils.config import augment_defaults, load_config
config = augment_defaults(load_config(os.path.join(gimm, "configs/gimmvfi/gimmvfi_f_arb.yaml")))
assert config.arch.type == "gimmvfi_f", config.arch.type
sys.path.insert(0, bim)
for name, rel in (("modules", "modules"), ("modules.components", "modules/components"), ("utils", "utils")):
    mod = types.ModuleType(name)
    mod.__path__ = [os.path.join(bim, rel)]
    sys.modules[name] = mod
sys.modules["modules.components"].register = lambda n: (lambda c: c)
from modules.components.bim_vfi.bim_vfi import BiMVFI
assert hasattr(BiMVFI, "forward_one_lvl")
from modules.components.bim_vfi.sn import SynthesisNetwork
assert hasattr(SynthesisNetwork, "forward_tiled")
print("imports ok", sys.version.split()[0], torch.__version__, numpy.__version__, cupy.__version__)
'''


def main():
    root = os.path.abspath(sys.argv[1])
    if os.path.exists(root):
        raise SystemExit(f"{root} already exists; refusing to overwrite a runtime")
    os.makedirs(os.path.dirname(root), exist_ok=True)
    # A plain directory inherits the parent folder's permissions; tempfile.mkdtemp would create an owner-only
    # folder that a non-elevated After Effects cannot read after the rename into place.
    stage = os.path.join(os.path.dirname(root), ".vfi-staging-" + uuid.uuid4().hex)
    os.mkdir(stage)
    try:
        dl = os.path.join(stage, "download")
        src = os.path.join(stage, "source")
        gimm = os.path.join(src, "gimm")
        bim = os.path.join(src, "bim")
        for url, nbytes, sha, _ in (GIMM_ZIP, BIM_ZIP):
            download(url, os.path.join(dl, url.split("/")[-3] + ".zip"), "archives", nbytes, sha)
        download(GIMM_CKPT[0], os.path.join(gimm, "pretrained_ckpt", "gimmvfi_f_arb_lpips.pt"), "weights",
                 GIMM_CKPT[1], GIMM_CKPT[2])
        download(FLOWFORMER[0], os.path.join(gimm, "pretrained_ckpt", "flowformer_sintel.pth"), "weights",
                 FLOWFORMER[1], FLOWFORMER[2])
        download_drive(BIM_DRIVE_ID, os.path.join(bim, "pretrained", "bim_vfi.pth"), "weights", *BIM_CKPT)

        say("code", "Unpacking the allowlisted files")
        extract(os.path.join(dl, "GIMM-VFI.zip"), GIMM_ZIP[3], GIMM_FILES + [GIMM_CONFIG], gimm)
        extract(os.path.join(dl, "BiM-VFI.zip"), BIM_ZIP[3], BIM_FILES, bim)
        shutil.rmtree(dl)
        patch(gimm, GIMM_PATCHES)
        patch(bim, BIM_PATCHES)

        venv = os.path.join(stage, "venv")
        # Private plug-in environment using the setup interpreter.
        env = dict(os.environ, PYTHONNOUSERSITE="1", PIP_DISABLE_PIP_VERSION_CHECK="1", PIP_REQUIRE_VIRTUALENV="1", PYTHONDONTWRITEBYTECODE="1")
        env.pop("PYTHONPATH", None)
        run([sys.executable, "-I", "-m", "venv", venv], "venv", env)
        py = venv_python(venv)
        # Platform markers in the lock choose the Linux or Windows CUDA packages.
        run([py, "-I", "-m", "pip", "install", "--no-deps", "--extra-index-url", INDEX, "-r", LOCK], "packages", env)
        say("verify", "Checking imports")
        say("verify", run([py, "-I", "-c", VERIFY, gimm, bim], "verify", env).strip())
        lock = run([py, "-I", "-m", "pip", "freeze"], "lock", env)
        with open(os.path.join(stage, "runtime-lock.txt"), "w") as f:
            f.write(lock)
        for base, dirs, _ in os.walk(src):
            for d in list(dirs):
                if d == "__pycache__":
                    shutil.rmtree(os.path.join(base, d))
                    dirs.remove(d)
        manifest = {
            "schema": "shiftloom-vfi-runtime-1",
            "gimm_commit": GIMM_COMMIT,
            "bim_commit": BIM_COMMIT,
            "hf_revision": HF_REV,
            "archives": {"gimm": {"url": GIMM_ZIP[0], "bytes": GIMM_ZIP[1], "sha256": GIMM_ZIP[2]},
                         "bim": {"url": BIM_ZIP[0], "bytes": BIM_ZIP[1], "sha256": BIM_ZIP[2]}},
            "install_lock_sha256": sha256_file(LOCK),
            "runtime_lock_sha256": sha256_file(os.path.join(stage, "runtime-lock.txt")),
            "models": {
                "gimm": {"source_tree_sha256": tree_sha256(gimm),
                         "checkpoint_sha256": GIMM_CKPT[2], "flowformer_sha256": FLOWFORMER[2]},
                "bim": {"source_tree_sha256": tree_sha256(bim), "checkpoint_sha256": BIM_CKPT[1]},
            },
            "attribution": ATTRIBUTION,
        }
        with open(os.path.join(stage, "manifest.json"), "w") as f:
            json.dump(manifest, f, indent=1, sort_keys=True)
        for ck in (os.path.join(gimm, "pretrained_ckpt", "gimmvfi_f_arb_lpips.pt"),
                   os.path.join(gimm, "pretrained_ckpt", "flowformer_sintel.pth"),
                   os.path.join(bim, "pretrained", "bim_vfi.pth")):
            os.chmod(ck, 0o444)
        os.rename(stage, root)
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    say("done", "GIMM-VFI and BiM-VFI are set up", 1.0)


if __name__ == "__main__":
    import signal
    signal.signal(signal.SIGTERM, _stop_child)
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, _stop_child)
    try:
        main()
    except SystemExit as e:
        if e.code not in (0, None):
            say("error", str(e.code))
            sys.exit(1)
