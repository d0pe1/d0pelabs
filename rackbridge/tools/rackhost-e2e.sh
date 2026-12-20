#!/usr/bin/env bash
# End-to-end test of the rackbridge Rack plugin in a sandboxed Rack Pro (VST3 in
# vcv-lab's rackhost, real time). Never touches the production Rack folder.
#
#   tools/rackhost-e2e.sh OUTDIR [SECS=45] [BLOCK=256]
#
# Patch (tools/rb-e2e.vcv, installed as the sandbox template):
#   RECV bus01 -> SEND bus02 (ch 1-2), LINK outputs -> SEND bus03 (ch 1-6).
# Processes:
#   linkpeer --bus 3  Link peer at $BPM (default 128; extra options in $LINKPEER_ARGS); first checks passively that no other Link
#                     peer is on the network (refuses otherwise), reads bus03 raw.
#   rackhost          Rack Pro VST3 against the sandbox, real time.
#   rbprobe loop 1 2  sine + click into bus01, receives bus02: THD+N, round trip.
# Needs: the d0pelabs plugin built at the repo root (make dist -> ../dist/d0pelabs), build/rbprobe.exe, build/linkpeer.exe, and
# the sandbox, made once with:
#   JQ=/c/msys64/mingw64/bin/jq.exe /c/temp/GitHub/vcv-lab/tools/make-sandbox.sh \
#     "$LOCALAPPDATA/vcv-lab/sandbox-rackbridge" Fundamental
set -euo pipefail

OUT="${1:?usage: rackhost-e2e.sh OUTDIR [SECS] [BLOCK]}"
SECS="${2:-45}"
BLOCK="${3:-256}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SANDBOX="${SANDBOX:-$LOCALAPPDATA/vcv-lab/sandbox-rackbridge}"
PROD="$LOCALAPPDATA/Rack2"
RACKHOST="${RACKHOST:-/c/temp/GitHub/vcv-lab/tools/rackhost/rackhost.exe}"
VST3="${VST3:-C:\\Program Files\\Common Files\\VST3\\VCV Rack 2.vst3\\Contents\\x86_64-win\\VCV Rack 2.vst3}"

[ -d "$SANDBOX/plugins-win-x64" ] || { echo "no sandbox at $SANDBOX (see header)" >&2; exit 1; }
if [ "$(cd "$SANDBOX" && pwd -W)" = "$(cd "$PROD" && pwd -W)" ]; then
  echo "refusing: sandbox is the production Rack folder" >&2; exit 1
fi
mkdir -p "$OUT"

# The standalone rackbridge plugin (before the d0pelabs merge) would add a second set of modules.
rm -rf "$SANDBOX/plugins-win-x64/rackbridge" "$SANDBOX/plugins-win-x64/d0pelabs"
cp -r "$HERE/../dist/d0pelabs" "$SANDBOX/plugins-win-x64/d0pelabs"
PATCH="${PATCH:-$HERE/tools/rb-e2e.vcv}"
cp "$PATCH" "$SANDBOX/template.vcv"
cp "$PATCH" "$SANDBOX/template-plugin.vcv"
rm -f "$SANDBOX/autosave/patch.json" 2>/dev/null || true

MEASURE=$((SECS - 15))
"$HERE/build/linkpeer.exe" --bus 3 --bpm "${BPM:-128}" --ppqn 4 --quantum 4 --secs "$MEASURE" ${LINKPEER_ARGS:-} > "$OUT/linkpeer.txt" 2>&1 &
LP=$!
sleep 4
if ! kill -0 "$LP" 2>/dev/null; then
  echo "linkpeer stopped early:" >&2; cat "$OUT/linkpeer.txt" >&2; exit 3
fi

"$RACKHOST" --vst3 "$VST3" --user-dir "$(cd "$SANDBOX" && pwd -W)" --seconds "$SECS" --sr 48000 \
  --block "$BLOCK" > "$OUT/rackhost.log" 2>&1 &
RH=$!
sleep 5
"$HERE/build/rbprobe.exe" loop 1 2 --secs "$MEASURE" --block 128 > "$OUT/rbprobe.txt" 2>&1 || true
wait "$LP" || true
wait "$RH" || true
cp "$SANDBOX/log.txt" "$OUT/rack-log.txt" 2>/dev/null || true
echo "== rbprobe"; tail -12 "$OUT/rbprobe.txt"
echo "== linkpeer"; tail -12 "$OUT/linkpeer.txt"
echo "== Rack log (rackbridge)"; grep -a "rackbridge" "$OUT/rack-log.txt" | tail -20 || true
