#!/usr/bin/env bash
# Convert a VCV Rack 2 patch that uses the separate FDAM, MINOTAUR or rackbridge plugins to the
# d0pe.labs plugin (slug "d0pelabs"): every module whose plugin is one of those three now names
# "d0pelabs". Module slugs, settings, cables and everything else are kept as they are.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Never touches the original: it writes a new file next to it, "<name> (d0pelabs).vcv" (or the
# path you give), and refuses to overwrite anything.
#
# Use:  tools/migrate_patch.sh "My patch.vcv" ["My patch converted.vcv"]
#       tools/migrate_patch.sh patch.json [converted.json]      (a plain patch.json, e.g. autosave)
# Needs: jq, zstd, GNU tar (on Windows: MSYS2, e.g. /c/msys64/usr/bin and /c/msys64/mingw64/bin).
set -euo pipefail

in="${1:?usage: migrate_patch.sh <patch.vcv|patch.json> [output]}"
[ -f "$in" ] || { echo "no such file: $in" >&2; exit 1; }
case "$in" in
	*.json) out="${2:-${in%.json} (d0pelabs).json}" ;;
	*) out="${2:-${in%.vcv} (d0pelabs).vcv}" ;;
esac
[ "$out" != "$in" ] || { echo "output must differ from the input" >&2; exit 1; }
[ ! -e "$out" ] || { echo "will not overwrite $out" >&2; exit 1; }

filter='.modules |= map(if (.plugin == "FDAM" or .plugin == "MINOTAUR" or .plugin == "rackbridge") then .plugin = "d0pelabs" else . end)'
count='[.modules[] | select(.plugin == "FDAM" or .plugin == "MINOTAUR" or .plugin == "rackbridge")] | length'

if [ "$(head -c 1 "$in")" = "{" ]; then
	n=$(jq "$count" "$in")
	jq "$filter" "$in" > "$out"
else
	tmp=$(mktemp -d)
	trap 'rm -rf "$tmp"' EXIT
	zstd -q -d -c "$in" | tar --warning=no-unknown-keyword -x -C "$tmp"
	[ -f "$tmp/patch.json" ] || { echo "$in: no patch.json inside (not a Rack 2 patch?)" >&2; exit 1; }
	n=$(jq "$count" "$tmp/patch.json")
	jq "$filter" "$tmp/patch.json" > "$tmp/patch.json.new"
	mv "$tmp/patch.json.new" "$tmp/patch.json"
	(cd "$tmp" && tar --format=ustar -c -f - .) | zstd -q -o "$out"
fi
echo "$out: $n module(s) moved to the d0pe.labs plugin"
