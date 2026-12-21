#!/usr/bin/env bash
# Builds the release bundles: one zip per platform with the Rack plugin, the docs that
# answer "how do I install this", and (Windows) the rackbridge DAW plug-ins.
#
#   tools/make_bundle.sh <version> <win .vcvplugin> <lin .vcvplugin> <rackbridge.vst3 folder> <out dir>
#
# Writes <out>/d0pelabs-<version>-windows.zip and <out>/d0pelabs-<version>-linux.zip.
# On Windows it zips with C:/Windows/System32/tar.exe (bsdtar); elsewhere with `zip`.
set -euo pipefail

if [ $# -ne 5 ]; then
  sed -n 2,8p "$0"
  exit 2
fi
ver=$1 win=$2 lin=$3 vst3=$4 out=$5
repo=$(cd "$(dirname "$0")/.." && pwd)

for f in "$win" "$lin"; do [ -f "$f" ] || { echo "missing: $f" >&2; exit 1; }; done
[ -f "$vst3/Contents/x86_64-win/rackbridge.vst3" ] || { echo "not a rackbridge.vst3 bundle: $vst3" >&2; exit 1; }
grep -q "\"version\": \"$ver\"" "$repo/plugin.json" || { echo "plugin.json is not version $ver" >&2; exit 1; }

mkdir -p "$out"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

docs() {
  cp "$repo/INSTALL.md" "$repo/README.md" "$repo/CHANGELOG.md" "$repo/LICENSE" "$1/"
}

w="$stage/d0pelabs-$ver-windows"
mkdir -p "$w"
cp "$win" "$w/d0pelabs-$ver-win-x64.vcvplugin"
cp -r "$vst3" "$w/rackbridge.vst3"
docs "$w"

l="$stage/d0pelabs-$ver-linux"
mkdir -p "$l"
cp "$lin" "$l/d0pelabs-$ver-lin-x64.vcvplugin"
docs "$l"

outabs=$(cd "$out" && pwd)
for d in windows linux; do
  rm -f "$outabs/d0pelabs-$ver-$d.zip"
  if [ -x /c/Windows/System32/tar.exe ]; then
    (cd "$stage" && /c/Windows/System32/tar.exe -a -cf "$(cygpath -w "$outabs/d0pelabs-$ver-$d.zip")" "d0pelabs-$ver-$d")
  else
    (cd "$stage" && zip -qr "$outabs/d0pelabs-$ver-$d.zip" "d0pelabs-$ver-$d")
  fi
  echo "$outabs/d0pelabs-$ver-$d.zip"
done
