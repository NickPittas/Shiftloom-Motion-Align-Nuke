#!/usr/bin/env bash
# Run from the distribution root. Package only qualified release inputs.
set -euo pipefail
out=${1:?pass the portable Nuke build directory}
data=${2:?pass a provisioned ShiftloomPlugins directory}
dest=${3:?pass output payload.tar.gz}
stage=$(mktemp -d "$(dirname "$dest")/bundle.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
node="$stage/Shiftloom-17.1"
mkdir -p "$node"/{shiftloom_native,tools} "$stage/runtime"/{models,python,rife-profiles}
cp -L "$out/ShiftloomMotionAlignNuke17_1.so" "$node/ShiftloomMotionAlign.so"
for alias in ShiftloomFrameRepairNDK ShiftloomRetime;do ln -s ShiftloomMotionAlign.so "$node/$alias.so";done
cp -L "$out"/libopencv_{video,imgproc,core}.so.412 "$node"
git show HEAD:nuke/menu.py > "$node/menu.py"
for file in native widgets results;do git show HEAD:nuke/Shiftloom/$file.py > "$node/shiftloom_native/$file.py";done
cp runtime/{motion_align_face.py,motion-align-face-lock.txt,motion_align_pose.py,motion-align-pose-provenance.txt} framerepair/{rife_worker.py,vfi_worker.py} "$node/tools"
cp -a --reflink=auto "$data/cpython" "$stage/"
cp -a --reflink=auto "$data"/runtime/python/{rife,vfi,motion-align-face} "$stage/runtime/python/"
cp -a "$data/runtime/models/motion-align-face" "$stage/runtime/models/"
cp -a "$data/runtime/models/motion-align-pose" "$stage/runtime/models/"
cp "$data"/runtime/rife-profiles/{cuda,gimm-cuda,bim-cuda}.json "$stage/runtime/rife-profiles/"
# Ship libraries and weights, never a build machine's interpreters, profiles of
# unrelated hardware, activation scripts, cache, user settings or render data.
for v in "$stage"/runtime/python/{rife,vfi,motion-align-face/1.4.0}/venv; do
    rm -rf "$v/bin" "$v/pyvenv.cfg"
done
find "$stage/cpython/bin" -mindepth 1 ! -name python3.12 -delete
rm -rf "$stage"/cpython/{include,lib/pkgconfig,lib/python3.12/config-*}
sed -i -E 's@/home/[^"]*/cpython-3\.12\.9-linux-x86_64-gnu@/opt/shiftloom-python@g' "$stage"/cpython/lib/python3.12/_sysconfigdata_*.py
if find "$stage" -type l -lname '/*' -print -quit | grep -q .; then echo 'Absolute runtime symlink' >&2; exit 1;fi
if [[ ${4:-} == --online ]]; then
    source "$(dirname "$0")/runtime-files.sh"
    # Never leave extra parts from a previous build in the release.
    mkdir "$dest"
    tar --sort=name --owner=0 --group=0 --numeric-owner -C "$stage" -cf - Shiftloom-17.1 runtime/rife-profiles | gzip -1n > "$dest/nodes.tar.gz"
    runtime_files "$stage" | split -b 1024M -d - "$stage/runtime.part"
    cat "$stage"/runtime.part* | sha256sum | cut -d' ' -f1 > "$stage/runtime.sha256"
    printf '%s\0' "$stage"/runtime.part* | xargs -0 -P 5 -n1 bash -ec 'gzip -1nc "$2" > "$1/${2##*/}.gz"' _ "$dest"
    mv "$stage/runtime.sha256" "$dest/"
else
    tar --sort=name --owner=0 --group=0 --numeric-owner --exclude=__pycache__ --exclude='*.pyc' -C "$stage" -cf - Shiftloom-17.1 cpython runtime | gzip -1n > "$dest"
fi
