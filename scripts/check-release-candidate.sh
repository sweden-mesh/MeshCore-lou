#!/bin/bash
# Checks scripts/release-candidate.sh on a small made-up candidate, with a throwaway key and no
# upload (L22-X37): a core image and a companion image (lou-22's `<env>-<version>-<hash>`, no MCU
# or features), and a companion image of another revision.
#
#   scripts/check-release-candidate.sh
#
# - the companion images are files of the release, and not rows of firmware-index.json;
# - the index lists exactly the repeater images;
# - a companion image of another revision is refused, as any image is.
# Works in .pio/check-release-candidate (git ignores .pio); needs python with pycryptodome
# (PYTHON=..., as release-candidate.sh).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="${PYTHON:-python3}"
W="$ROOT/.pio/check-release-candidate"
rm -rf "$W"
mkdir -p "$W/cand"
"$PY" "$ROOT/scripts/manifest.py" --keygen "$W/test.key" >/dev/null
CORE=Xiao_nrf52_repeater-nrf52840-v1.19.0-lou-99rc-asarrc-0123456.zip
COMP=Heltec_v3_companion_radio_ble-v1.19.0-lou-99rc-0123456.bin
COMPM=Heltec_v3_companion_radio_ble-v1.19.0-lou-99rc-0123456-merged.bin
make_candidate() {
  rm -rf "$W/cand" "$W/out"; mkdir -p "$W/cand"
  (cd "$W/cand" && for f in "$@"; do printf '%s' "$f" > "$f"; done && sha256sum -- * > SHA256SUMS)
}
run() {
  PYTHON="$PY" bash "$ROOT/scripts/release-candidate.sh" -c "$W/cand" -t v1.19.0-lou-99rc -k "$W/test.key" -o "$W/out" 2>&1
}
fails=0
bad() { echo "FAIL: $*"; fails=$((fails + 1)); }

make_candidate "$CORE" "$COMP" "$COMPM"
out=$(run) || bad "a candidate with a companion image was refused: $out"
for f in "$CORE" "$COMP" "$COMPM"; do
  [ -f "$W/out/$f" ] || bad "$f is not among the release's files"
done
rows=$("$PY" -c 'import json,sys; print(" ".join(sorted(r["file"] for r in json.load(open(sys.argv[1]))["images"])))' "$W/out/firmware-index.json" 2>/dev/null || true)
[ "$rows" = "$CORE" ] || bad "firmware-index.json lists '$rows', not only the repeater image"

make_candidate "$CORE" "Heltec_v3_companion_radio_ble-v1.19.0-lou-98rc-0123456.bin"
if out=$(run); then bad "a companion image of another revision was accepted"; fi

[ "$fails" = 0 ] || exit 1
echo "release-candidate.sh: companion images are release files, not index rows; another revision's is refused"
