#!/usr/bin/env bash
online=0
reuse=0
downloads=()
set -euo pipefail
umask 077
die() { echo "Shiftloom: $*" >&2; exit 1; }
[[ $EUID != 0 ]] || die 'Run as the Nuke user without sudo.'
[[ $(uname -sm) == 'Linux x86_64' ]] || die 'Requires x86-64 Linux.'
[[ -z ${SHIFTLOOM_PLUGIN_RUNTIME:-} ]] || die 'Unset SHIFTLOOM_PLUGIN_RUNTIME before installing or using the bundled runtime.'
for tool in tar gzip sha256sum awk tail flock pgrep ldd; do command -v "$tool" >/dev/null || die "Missing $tool"; done
host=${NUKE_DIR:-/opt/Nuke17.1v1}
[[ -x $host/Nuke17.1 && -f $host/libDDImage.so ]] || die 'Set NUKE_DIR to the Nuke 17.1 installation directory.'
profile=$HOME/.nuke
base=${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins
[[ $base = /* && $HOME = /* ]] || die 'HOME and XDG_DATA_HOME must be absolute.'
idle() {
    if pgrep -u "$UID" -x 'Nuke17\.1|Nuke17\.1.bin' >/dev/null ||
       pgrep -u "$UID" -f '/(motion_align_face|rife_worker|vfi_worker)\.py([[:space:]]|$)' >/dev/null; then
        die 'Finish all jobs and exit Nuke before installation.'
    fi
}
idle
mkdir -p "$base" "$profile"
exec 9>"$base/.install.lock"
flock -n 9 || die 'An installer is already running.'
init=$profile/init.py
[[ ! -L $init && ( ! -e $init || -f $init ) ]] || die "Cannot safely edit $init"
node=Shiftloom-17.1
for d in "$base/cpython" "$base/runtime" "$profile/$node"; do
    [[ ! -L $d && ( ! -e $d || -d $d ) ]] || die "Unexpected destination $d"
done
[[ ! -e $profile/$node || -f $profile/$node/ShiftloomMotionAlign.so ]] || die 'Unrecognized Shiftloom folder.'
[[ ! -e $base/cpython || -f $base/cpython/bin/python3.12 ]] || die 'Unrecognized Python folder.'
[[ ! -e $base/runtime || -f $base/runtime/python/rife/manifest.json || -f $base/runtime/python/motion-align-face/1.4.0/ready.json ]] || die 'Unrecognized runtime folder.'
[[ ! -e $profile/ShiftloomMotionAlign ]] || die 'Move the older ShiftloomMotionAlign directory outside the Nuke profile first.'
# ONLINE_CONFIG
if (( ! online )); then
    payload() { tail -n +"$(awk '/^__SHIFTLOOM_PAYLOAD__$/ {print NR+1; exit}' "$0")" "$0"; }
    echo 'Checking offline package...'
    [[ $(payload | sha256sum | cut -d' ' -f1) = @SHA256@ ]] || die 'Damaged installer.'
fi
stage=$(mktemp -d "$base/.install.XXXXXXXX")
temp=
backup=
saved=()
placed=()
cleanup() {
    local rc=$?
    trap - EXIT INT TERM
    if (( rc != 0 )); then
        for p in "${placed[@]}"; do mv -- "$p" "$stage/failed-${p##*/}" || true; done
        for p in "${saved[@]}"; do mv -- "$backup/${p##*/}" "$p" || echo "Restore $p from $backup" >&2; done
    fi
    rm -rf -- "$stage"
    if [[ -n $temp ]]; then rm -rf -- "$temp"; fi
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
temp=$(mktemp -d "$profile/.shiftloom.XXXXXXXX")
if (( online )); then
    online_unpack
else
    echo 'Unpacking Nuke nodes, Face and RIFE CUDA...'
    payload | tar -xzf - --no-same-owner -C "$stage"
fi
cp -a "$stage/$node" "$temp/"
module=$temp/$node/ShiftloomMotionAlign.so
deps=$(LD_LIBRARY_PATH="$host" ldd "$module" 2>&1) || die "$deps"
if grep -q 'not found' <<< "$deps"; then die "$deps"; fi
echo 'Checking host registration...'
"$stage/cpython/bin/python3.12" -IB - "$init" "$temp/init.py" <<'PY'
from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:])
old=src.read_bytes() if src.exists() else b''
block=b'''# Shiftloom native nodes and dock
if (nuke.NUKE_VERSION_MAJOR, nuke.NUKE_VERSION_MINOR) == (17, 1):
    nuke.pluginAddPath("./Shiftloom-17.1")
'''
if old.count(b'Shiftloom-17.1')!=old.count(block) or old.count(block)>1:
    raise SystemExit('Existing custom Shiftloom registration in init.py. Resolve it before installing.')
if b'pluginAddPath' in old and b'ShiftloomMotionAlign' in old:
    raise SystemExit('Legacy ShiftloomMotionAlign registration in init.py.')
new=old if block in old else old+b'\nimport nuke\n'+block
compile(new,str(src),'exec')
dst.write_bytes(new)
if src.exists(): dst.chmod(src.stat().st_mode & 0o777)
PY
configure() {
    for v in "$1"/runtime/python/{rife,vfi,motion-align-face/1.4.0}/venv; do
        mkdir -p "$v/bin"
        ln -sfn "$1/cpython/bin/python3.12" "$v/bin/python"
        printf 'home = %s/cpython/bin\ninclude-system-site-packages = false\nversion = 3.12.9\n' "$1" > "$v/pyvenv.cfg"
    done
}
if (( ! reuse )); then configure "$stage"; fi
echo 'Loading the Face model...'
MPLCONFIGDIR="$stage/mpl" "$stage/runtime/python/motion-align-face/1.4.0/venv/bin/python" -IB "$temp/$node/tools/motion_align_face.py" --model "$stage/runtime/models/motion-align-face/float16-1/face_landmarker.task" </dev/null
echo 'Running RIFE CUDA inference...'
"$stage/runtime/python/rife/venv/bin/python" -IB - "$temp/$node/tools/rife_worker.py" "$stage/runtime" <<'PY'
import hashlib,json,runpy,sys
from pathlib import Path
worker,root=map(Path,sys.argv[1:])
api=runpy.run_path(str(worker))
model,torch,device,ident=api['load_runtime']({'runtime_dir':str(root/'python/rife'),'backend':'cuda'})
profile=json.loads((root/'rife-profiles/cuda.json').read_text())
ident['worker_sha256']=hashlib.sha256(worker.read_bytes()).hexdigest()
for k in ('worker_sha256','source_tree_sha256','flownet_sha256','runtime_lock_sha256','manifest_sha256','transport','backend'):
    if ident[k]!=profile[k]: raise SystemExit('RIFE profile mismatch: '+k)
a=torch.zeros(1,3,64,64)
image=api['run_model'](model,torch,device,a,1-a,64,64,0.5)
if image.shape!=(64,64,3) or not torch.isfinite(torch.from_numpy(image)).all(): raise SystemExit('Invalid RIFE output')
print('RIFE CUDA passed on',ident['device_name'])
PY
for vm in gimm bim; do
    echo "Running $vm CUDA inference..."
    "$stage/runtime/python/vfi/venv/bin/python" -IB - "$temp/$node/tools/vfi_worker.py" "$stage/runtime" "$vm" <<'PY'
import hashlib,json,runpy,sys
from pathlib import Path
worker,root=map(Path,sys.argv[1:3])
name=sys.argv[3]
profile=json.loads((root/f'rife-profiles/{name}-cuda.json').read_text())
api=runpy.run_path(str(worker))
model,torch,device,ident=api['load_runtime']({'runtime_dir':str(root/'python/vfi'),'backend':'cuda','model':name})
ident['worker_sha256']=hashlib.sha256(worker.read_bytes()).hexdigest()
for k in ('worker_sha256','source_tree_sha256','flownet_sha256','runtime_lock_sha256','manifest_sha256','transport','backend'):
    if ident[k]!=profile[k]: raise SystemExit(name+' profile mismatch: '+k)
a=torch.zeros(1,3,256,256)
image=api['run_model'](model,torch,device,a,1-a,256,256,0.5)
if image.shape!=(256,256,3) or not torch.isfinite(torch.from_numpy(image)).all(): raise SystemExit('Invalid '+name+' output')
print(name,'CUDA passed on',ident['device_name'])
PY
done
idle
backup=$(mktemp -d "$base/backup-$(date +%Y%m%d-%H%M%S)-XXXX")
echo "Backup: $backup"
previous=("$profile/$node")
if (( ! reuse )); then previous+=("$base/runtime" "$base/cpython"); fi
for p in "${previous[@]}"; do
    if [[ -e $p ]]; then mv -- "$p" "$backup/"; saved+=("$p"); fi
done
if (( ! reuse )); then
    for d in cpython runtime; do mv -- "$stage/$d" "$base/"; placed+=("$base/$d"); done
    configure "$base"
fi
mv -- "$temp/$node" "$profile/"; placed+=("$profile/$node")
if [[ -f $init ]]; then cp -p "$init" "$backup/init.py"; fi
mv -f -- "$temp/init.py" "$init"
if (( online )); then rm -f -- "${downloads[@]}" || echo "Could not clear $cache" >&2; fi
# The new version is in place: nothing is rolled back any more and the previous runtime can go.
saved=()
placed=()
rm -rf -- "$backup/runtime" "$backup/cpython" || echo "Could not clear $backup" >&2
echo "Installed Motion Align, Frame Repair and Shiftloom Retimer in $profile/$node"
exit 0
__SHIFTLOOM_PAYLOAD__
