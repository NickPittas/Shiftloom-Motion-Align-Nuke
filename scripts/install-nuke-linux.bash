# The release builder sets size and sha above and appends the ZIP after exit.
export PATH=/usr/bin:/bin
for tool in pgrep unzip sha256sum python3; do
  command -v "$tool" >/dev/null || { echo "Install $tool first." >&2; exit 1; }
done
if pgrep -x 'Nuke([0-9]+([.][0-9]+)*(v[0-9]+)?)?' >/dev/null; then
  echo "Finish all jobs, save and close Nuke before installing." >&2
  exit 1
else
  [[ $? == 1 ]] || exit 1
fi
if (( EUID == 0 )); then echo 'Run as your desktop user. The installer asks for sudo only for system bundles.' >&2; exit 1; fi
case "${1-}" in
  --remove-panel) panel=remove ;;
  --panel) panel=yes ;;
  --ofx-only) panel=no ;;
  "")
    panel=no
    if [[ -t 0 ]]; then
      read -r -p "Install the Shiftloom artist panel for your Nuke account? [y/N] " answer
      if [[ "$answer" == [Yy]* ]]; then panel=yes; fi
    fi ;;
  *) echo "Use --panel, --ofx-only or --remove-panel" >&2; exit 1 ;;
esac
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
tail -c "$size" -- "$0" > "$work/package.zip"
cd "$work"
echo "$sha  package.zip" | sha256sum --check --status || { echo "Damaged installer." >&2; exit 1; }
umask 022
unzip -q package.zip
sha256sum --check --quiet SHA256SUMS
bundles=(ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle)
for bundle in "${bundles[@]}"; do
  [[ -x "$bundle/Contents/Linux-x86-64/${bundle%.bundle}" ]] || exit 1
done
panel_files() {
python3 - "$1" <<'PY'
from pathlib import Path
import os, shutil, sys
home = Path.home()/".nuke"
menu = home/"menu.py"
dest = home/"Shiftloom"
line = b"import Shiftloom; Shiftloom.register()  # Shiftloom artist panel"
if home.is_symlink() or menu.is_symlink() or dest.is_symlink():
    sys.exit("Panel install stopped at a symbolic link. Your scripts were left alone.")
src = menu.read_bytes() if menu.exists() else b""
owned = dest/".shiftloom-panel"
if owned.is_symlink() or (dest.exists() and not owned.is_file()):
    sys.exit("Existing ~/.nuke/Shiftloom folder is not owned by this installer.")
files = ("__init__.py","panel.py","preview.py","widgets.py","results.py","delivery.py")
if sys.argv[1] in ("check","yes"):
    for path in (home,dest,menu):
        if path.exists() and not os.access(path, os.W_OK):
            sys.exit(f"Panel location is not writable: {path}")
    for name in files:
        target = dest/name
        if target.is_symlink() or (target.exists() and (not target.is_file() or target.stat().st_nlink!=1 or not os.access(target,os.W_OK))):
            sys.exit(f"Refusing to overwrite {target}")
    if sys.argv[1]=="check": sys.exit(0)
    dest.mkdir(parents=True,exist_ok=True)
    owned.touch()
    for name in files:
        source = Path("Shiftloom")/name
        shutil.copyfile(source,dest/name)
        if source.read_bytes() != (dest/name).read_bytes():
            sys.exit(f"Panel verification failed: {name}")
    if line not in src.splitlines():
        with menu.open("ab") as f:
            f.write((b"\n" if src and not src.endswith(b"\n") else b"")+line+b"\n")
    print("In Nuke, select a node and choose Shiftloom > Open selected node panel.")
else:
    if line in src.splitlines():
        menu.write_bytes(b"".join(v for v in src.splitlines(True) if v.rstrip(b"\r\n") != line))
    if owned.is_file():
        for name in files: (dest/name).unlink(missing_ok=True)
        cache = dest/"__pycache__"
        if not cache.is_symlink() and cache.is_dir():
            for name in files:
                for pyc in cache.glob(Path(name).stem + ".cpython-*.pyc"):
                    if pyc.is_file() and not pyc.is_symlink(): pyc.unlink()
            if not any(cache.iterdir()): cache.rmdir()
        # Keep the ownership marker if unrelated files remain.
        if set(dest.iterdir()) == {owned}:
            owned.unlink()
            dest.rmdir()
    print("Removed the Shiftloom panel. OFX nodes and saved results are unchanged.")
PY
}
if [[ $panel == yes ]]; then panel_files check; fi
if [[ $panel != remove ]]; then
  grep -E '  Shiftloom(MotionAlign|FrameRepair)\.ofx\.bundle/' SHA256SUMS > bundles.sha256
  sudo -- /bin/bash -eu -c '
    dest=/usr/OFX/Nuke
    mkdir -p "$dest"
    stage=$(mktemp -d "$dest/.shiftloom-XXXXXXXX")
    trap "rm -rf -- \"\$stage\"" EXIT
    for bundle in ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle; do
      cp -R --no-preserve=ownership -- "$bundle" "$stage/"
      chmod -R a+rX,go-w "$stage/$bundle"
    done
    for bundle in ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle; do
      rm -rf -- "$dest/$bundle"
      mv -T -- "$stage/$bundle" "$dest/$bundle"
    done
  '
  (cd /usr/OFX/Nuke && sha256sum --check --quiet "$work/bundles.sha256")
  echo "Installed and verified both Shiftloom OFX nodes."
fi
if [[ $panel != no ]]; then panel_files "$panel"; fi
exit 0
