# The release builder sets size and sha above and appends the ZIP after exit.
export PATH=/usr/bin:/bin
for tool in pgrep unzip sha256sum; do
  command -v "$tool" >/dev/null || { echo "Install $tool first." >&2; exit 1; }
done
if pgrep -x 'Nuke([0-9]+([.][0-9]+)*(v[0-9]+)?)?' >/dev/null; then
  echo "Nuke is running. Finish all jobs, save and close Nuke, then run this installer again." >&2
  exit 1
else
  [[ $? == 1 ]] || exit 1
fi
if (( EUID != 0 )); then
  echo "Installing both Shiftloom plug-ins for all users. Enter your Linux password if prompted."
  exec sudo -- /bin/bash "$0"
fi

dest=/usr/OFX/Nuke
mkdir -p "$dest"
work=$(mktemp -d "$dest/.shiftloom-XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
tail -c "$size" -- "$0" > "$work/package.zip"
cd "$work"
echo "$sha  package.zip" | sha256sum --check --status || {
  echo "Damaged installer. Download it again. No plug-ins were changed." >&2
  exit 1
}
umask 022
unzip -q package.zip
bundles=(ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle)
for bundle in "${bundles[@]}"; do
  [[ -x "$bundle/Contents/Linux-x86-64/${bundle%.bundle}" ]] || {
    echo "Missing or non-executable plug-in in $bundle" >&2
    exit 1
  }
  chmod 755 "$bundle"
done
sha256sum --check --quiet SHA256SUMS
for bundle in "${bundles[@]}"; do
  rm -rf -- "$dest/$bundle"
  mv -T -- "$bundle" "$dest/$bundle"
done
(cd "$dest" && sha256sum --check --quiet "$work/SHA256SUMS")
echo "Installed and verified Frame Repair and Motion Align."
echo "Open Nuke, press Tab in the Node Graph and type Shiftloom."
exit 0
