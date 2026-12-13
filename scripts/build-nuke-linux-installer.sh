#!/usr/bin/env bash
# Append a verified release ZIP to the installer, keeping the download to one file.
set -euo pipefail
zip=${1:?Pass the Linux OFX ZIP}
out=$(dirname "$zip")/Shiftloom-Nuke-Linux.run
unzip -tq "$zip"
hash=$(sha256sum < "$zip")
size=$(stat -c %s "$zip")
{
  printf '#!/usr/bin/env bash\nset -euo pipefail\nsize=%s\nsha=%s\n' "$size" "${hash%% *}"
  cat "$(dirname "$0")/install-nuke-linux.bash"
  cat "$zip"
} > "$out"
chmod 755 "$out"
sha256sum "$out"
