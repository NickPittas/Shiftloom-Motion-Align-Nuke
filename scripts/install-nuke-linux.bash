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
if [[ $panel != remove ]]; then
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
  echo "Installed both Shiftloom OFX nodes."
fi
if [[ $panel != no ]]; then
python3 - "$panel" <<'PY'
from pathlib import Path
import shutil, sys
home = Path.home()/".nuke"
menu = home/"menu.py"
dest = home/"Shiftloom"
line = b"import Shiftloom; Shiftloom.register()  # Shiftloom artist panel"
if menu.is_symlink() or dest.is_symlink():
    sys.exit("Panel install stopped at a symbolic link. Your scripts were left alone.")
src = menu.read_bytes() if menu.exists() else b""
owned = dest/".shiftloom-panel"
if dest.exists() and not owned.is_file():
    sys.exit("Existing ~/.nuke/Shiftloom folder is not owned by this installer.")
files = ("__init__.py","panel.py","preview.py","widgets.py","results.py","delivery.py")
if sys.argv[1]=="yes":
    dest.mkdir(parents=True,exist_ok=True)
    owned.touch()
    for name in files:
        if (dest/name).is_symlink(): sys.exit("Refusing to overwrite a link")
        shutil.copyfile(Path("Shiftloom")/name,dest/name)
    if line not in src.splitlines():
        with menu.open("ab") as f:
            f.write((b"\n" if src and not src.endswith(b"\n") else b"")+line+b"\n")
    print("In Nuke, select a node and choose Shiftloom > Open selected node panel.")
else:
    if line in src.splitlines():
        menu.write_bytes(b"".join(v for v in src.splitlines(True) if v.rstrip(b"\r\n") != line))
    if owned.is_file():
        for name in files: (dest/name).unlink(missing_ok=True)
        owned.unlink()
        if not any(dest.iterdir()): dest.rmdir()
    print("Removed the Shiftloom panel. OFX nodes and saved results are unchanged.")
PY
fi
exit 0
