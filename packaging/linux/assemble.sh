#!/usr/bin/env bash
set -euo pipefail
payload=${1:?payload.tar.gz}
dest=${2:?destination directory}
mkdir -p "$dest"
name=Shiftloom-Nuke-17.1-Linux-x86_64.run
hash=$(sha256sum "$payload")
sed "s/@SHA256@/${hash%% *}/" "$(dirname "$0")/install.sh" > "$dest/$name.new"
cat "$payload" >> "$dest/$name.new"
chmod 755 "$dest/$name.new"
mv "$dest/$name.new" "$dest/$name"
(cd "$dest" && sha256sum "$name" > "$name.sha256")
