# Included in the standalone downloader with release-specific SHA-256 values.
mirror=0
case $# in
    0) url=$release_url ;;
    2) mirror=1; [[ $1 == --base-url ]] || die 'Expected --base-url URL'; url=${2%/} ;;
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

# Only GitHub's API receives credentials. Custom mirrors always use curl.
github_assets=
if (( $# == 0 )) && command -v gh >/dev/null; then
    repo=NickPittas/Shiftloom-Motion-Align-Nuke
    github_assets=$(gh release view "${release_url##*/}" -R "github.com/$repo" \
        --json assets --jq '.assets[] | [.name,.apiUrl] | @tsv' 2>/dev/null) || github_assets=
fi

download() {
    local name=$1 hash=$2 bytes=$3 part="$cache/$2.part"
    [[ ! -L $part && ( ! -e $part || -f $part ) ]] || die "Unexpected cache entry for $name"
    if [[ ! -f $part || $(stat -c %s "$part") -lt $bytes ]]; then
        echo "Downloading $name ($bytes bytes)"
        if [[ -n $github_assets ]]; then
            local endpoint offset
            endpoint=$(awk -F '\t' -v n="$name" '$1==n {print $2}' <<< "$github_assets")
            [[ $endpoint == "https://api.github.com/repos/$repo/releases/assets/"* && ${endpoint##*/} =~ ^[0-9]+$ ]] || die "Missing release asset $name"
            offset=0
            if [[ -f $part ]]; then offset=$(stat -c %s "$part"); fi
            echo "GitHub download from byte $offset"
            gh api --hostname github.com -H 'Accept: application/octet-stream' \
                -H "Range: bytes=$offset-" "$endpoint" >> "$part" || \
                die "Download interrupted for $name. Run the installer again to resume."
        else
            curl -q --progress-bar --proto "$protocols" --proto-redir "$protocols" --location --fail \
                --retry 3 --connect-timeout 20 --speed-limit 1024 --speed-time 90 \
                --continue-at - --output "$part" "$url/$name" || {
                    local rc=$?
                    if [[ $rc == 33 ]]; then rm -f -- "$part"; fi
                    if (( ! mirror )); then echo 'For private releases, install GitHub CLI and run gh auth login with a repository member account.' >&2; fi
                    die "Download failed for $name. Run this installer again to continue."
                }
        fi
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
    for v in cuda gimm-cuda bim-cuda; do
        cmp -s "$stage/runtime/rife-profiles/$v.json" "$base/runtime/rife-profiles/$v.json" || return 1
    done
    for v in "$base"/runtime/python/{rife,vfi,motion-align-face/1.4.0}/venv; do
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
