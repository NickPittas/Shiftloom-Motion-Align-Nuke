#!/usr/bin/env bash
# Append a verified release ZIP to the installer, keeping the download to one file.
set -euo pipefail
zip=${1:?Pass the Linux OFX ZIP}
out=$(dirname "$zip")/Shiftloom-Nuke-Linux.run
unzip -tq "$zip"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
unzip -q "$zip" -d "$work"
(
  cd "$work"
  sha256sum --check --quiet SHA256SUMS
  for member in Shiftloom/{__init__,panel,preview,results,widgets,delivery}.py Shiftloom{MotionAlign,FrameRepair}.ofx.bundle/Contents/Linux-x86-64/*.ofx; do
    [[ -s "$member" && ! -L "$member" ]] && grep -Fqx "$(sha256sum "$member")" SHA256SUMS || {
      echo "Missing or unchecked package member: $member" >&2
      exit 1
    }
  done
)
hash=$(sha256sum < "$zip")
size=$(stat -c %s "$zip")
{
  printf '#!/usr/bin/env bash\nset -euo pipefail\nsize=%s\nsha=%s\n' "$size" "${hash%% *}"
  cat "$(dirname "$0")/install-nuke-linux.bash"
  cat "$zip"
} > "$out"
chmod 755 "$out"
sha256sum "$out"
