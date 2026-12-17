"""Build the AE release from an explicitly staged, host-tested Windows installation."""
import argparse
import concurrent.futures
import hashlib
import os
from pathlib import Path
import zipfile

def files(root, name):
    for path in sorted(root.iterdir()):
        if path.name == '__pycache__' or path.suffix in ('.pyc', '.pyo'):
            continue
        if path.is_symlink() or path.is_junction():
            raise ValueError(f'Linked entry {path}')
        key = name + '/' + path.name
        if path.is_dir():
            yield from files(path, key)
        elif path.name != 'pyvenv.cfg' and (path.parent.name != 'Scripts' or path.name in ('python.exe', 'pythonw.exe')):
            yield path, key

def pack(group):
    name, items = group
    out = args.output / name
    with zipfile.ZipFile(out, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=2) as z:
        for path, key in items:
            z.write(path, key)
    assert 0 < out.stat().st_size < 2**31
    with out.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    print(name, out.stat().st_size, digest, flush=True)
    return f'{name} {out.stat().st_size} {digest}'

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('output', type=Path)
    p.add_argument('--extension', type=Path, required=True)
    p.add_argument('--ffmpeg-build', type=Path, required=True)
    p.add_argument('--support', type=Path, required=True)
    p.add_argument('--data', type=Path, required=True)
    args = p.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    plugins = args.support / 'Plug-ins/Shiftloom'
    app = [(plugins / n, 'plugins/'+n) for n in ('ShiftloomControls.aex','ShiftloomFrameRepairAE.aex','ShiftloomMotionAlign2AE.aex','ShiftloomRetimeAE.aex','rife_worker.py','vfi_worker.py')]
    with zipfile.ZipFile(args.extension) as panel:
        for entry in ['CSXS/manifest.xml','META-INF/signatures.xml','index.html','host/bridge.jsx','panel.js','panel.css']:
            panel.getinfo(entry)
    app.append((args.extension,'Shiftloom.zxp'))
    for sub in ('tools','runtime'):
        app.extend(files(plugins/sub, 'plugins/'+sub))
    app = [(path, key) for path,key in app if key != 'plugins/tools/ffmpeg.exe' and not key.startswith('plugins/tools/ffmpeg-source/')]
    root = args.ffmpeg_build
    app.extend([(root/'ffmpeg-8.0.1/ffmpeg.exe', 'plugins/tools/ffmpeg.exe'),
                (root/'ffmpeg-8.0.1/COPYING.LGPLv2.1', 'plugins/tools/ffmpeg-source/COPYING.LGPLv2.1'),
                (root/'ffmpeg-8.0.1.tar.xz', 'plugins/tools/ffmpeg-source/ffmpeg-8.0.1.tar.xz'),
                (Path(__file__).with_name('build-ffmpeg.sh'), 'plugins/tools/ffmpeg-source/build-ffmpeg.sh')])
    groups = [('ae2026-effects.zip', app)]
    runtime = args.data / 'runtime'
    items = list(files(args.data/'cpython/cpython-3.12.9-windows-x86_64-none','runtime/cpython'))
    for sub in ('python/motion-align-face/1.4.0','models/motion-align-face/float16-1','models/motion-align-pose/e356612','python/rife','python/vfi'):
        items.extend(files(runtime/sub, 'runtime/'+sub))
    for name in ('cuda','cpu','gimm-cuda','bim-cuda'):
        sub = 'rife-profiles/'+name+'.json'
        items.append((runtime/sub,'runtime/'+sub))
    # Keep even incompressible packages below GitHub's per-asset limit.
    size = 0
    for path, key in items:
        if not size or size + path.stat().st_size > 1450*1024**2:
            groups.append((f'ae2026-runtime-{len(groups):02}.zip', []))
            size = 0
        groups[-1][1].append((path,key))
        size += path.stat().st_size
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        rows = list(pool.map(pack, groups))
    (args.output.parent/'assets.txt').write_text('\n'.join(rows)+'\n', encoding='ascii')
