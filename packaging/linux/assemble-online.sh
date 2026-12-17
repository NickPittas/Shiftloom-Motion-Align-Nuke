#!/usr/bin/env bash
# Build the small, standalone installer. SHA-256 values travel in the installer.
set -euo pipefail
dir=${1:?pass the online asset directory}
tag=${2:?pass a GitHub release tag}
[[ $tag =~ ^[a-zA-Z0-9._-]+$ ]] || exit 1
here=$(dirname "$0")
file="$dir/Shiftloom-Nuke-17.1-Linux-online.sh"
read -r runtime < "$dir/runtime.sha256"
[[ $runtime =~ ^[0-9a-f]{64}$ ]] || exit 1
asset() {
    local hash size
    hash=$(sha256sum < "$1")
    size=$(stat -c %s "$1")
    (( size > 0 && size < 2147483648 )) || exit 1
    printf '%s %s %s' "${1##*/}" "${hash%% *}" "$size"
}
{
    sed 's/^online=0$/online=1/; /^# ONLINE_CONFIG/,$d' "$here/install.sh"
    echo "release_url=https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/download/$tag"
    echo "runtime_hash=$runtime"
    echo -n 'nodes=('
    asset "$dir/nodes.tar.gz"
    echo ')'
    echo 'parts=('
    for part in "$dir"/runtime.part[0-9][0-9].gz; do
        printf "'"
        asset "$part"
        echo "'"
    done
    echo ')'
    cat "$here/runtime-files.sh" "$here/online.sh"
    sed '1,/^# ONLINE_CONFIG/d; /^if (( ! online )); then/,/^fi$/d; /^__SHIFTLOOM_PAYLOAD__$/d' "$here/install.sh"
} > "$file.new"
bash -n "$file.new"
chmod 755 "$file.new"
mv "$file.new" "$file"
(cd "$dir" && sha256sum "${file##*/}" > "${file##*/}.sha256")
