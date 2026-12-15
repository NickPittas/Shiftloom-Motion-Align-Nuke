# Included in the standalone downloader with release-specific SHA-256 values.
case $# in
    0) url=$release_url ;;
    2) [[ $1 == --base-url ]] || die 'Expected --base-url URL'; url=${2%/} ;;
    *) die 'Usage: bash installer.sh [--base-url URL]' ;;
esac
case "$url" in
    https://*) protocols='=https' ;;
    http://127.0.0.1:*)
        [[ $url =~ ^http://127\.0\.0\.1:[0-9]+(/.*)?$ ]] || die 'Invalid loopback URL.'
        protocols='=http,https' ;;
    *) die 'Use HTTPS or a loopback test server.' ;;
esac
for tool in curl stat cmp readlink; do command -v "$tool" >/dev/null || die "Missing $tool"; done
cache="$base/.downloads"
[[ ! -L $cache ]] || die 'Unexpected download cache link.'
mkdir -p "$cache"

download() {
    local name=$1 hash=$2 bytes=$3 part="$cache/$2.part"
    [[ ! -L $part && ( ! -e $part || -f $part ) ]] || die "Unexpected cache entry for $name"
    if [[ ! -f $part || $(stat -c %s "$part") -lt $bytes ]]; then
        echo "Downloading $name ($bytes bytes)"
        curl -q --progress-bar --proto "$protocols" --proto-redir "$protocols" --location --fail \
            --retry 3 --connect-timeout 20 --speed-limit 1024 --speed-time 90 \
            --continue-at - --output "$part" "$url/$name" || {
                local rc=$?
                if [[ $rc == 33 ]]; then rm -f -- "$part"; fi
                die "Download failed for $name. Run this installer again to continue."
            }
    fi
    if [[ $(stat -c %s "$part") != "$bytes" || $(sha256sum < "$part") != "$hash  -" ]]; then
        rm -f -- "$part"
        die "Checksum failed for $name. The installed files are unchanged."
    fi
    echo "Verified $name"
    downloads+=("$part")
}
can_reuse() {
    local v actual
    cmp -s "$stage/runtime/rife-profiles/cuda.json" "$base/runtime/rife-profiles/cuda.json" || return 1
    for v in "$base"/runtime/python/{rife,motion-align-face/1.4.0}/venv; do
        [[ $(readlink "$v/bin/python") == "$base/cpython/bin/python3.12" ]] || return 1
        grep -Fxq "home = $base/cpython/bin" "$v/pyvenv.cfg" || return 1
    done
    actual=$(runtime_files "$base" | sha256sum) || return 1
    [[ $actual == "$runtime_hash  -" ]]
}
online_unpack() {
    download "${nodes[@]}"
    tar -xzf "${downloads[0]}" --no-same-owner -C "$stage"
    echo 'Checking for an existing compatible runtime...'
    if can_reuse; then
        echo 'Reusing verified Python, Face and RIFE CUDA files.'
        reuse=1
        ln -s "$base/cpython" "$stage/cpython"
        ln -s "$base/runtime/python" "$base/runtime/models" "$stage/runtime/"
        return
    fi
    local entry name hash bytes
    for entry in "${parts[@]}"; do
        read -r name hash bytes <<< "$entry"
        download "$name" "$hash" "$bytes"
    done
    echo 'Installing the verified runtime...'
    gzip -dc -- "${downloads[@]:1}" | tar -xf - --no-same-owner -C "$stage"
}
