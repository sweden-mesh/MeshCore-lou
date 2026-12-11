#!/bin/bash
# Turn a CI candidate into one signed release, on the release host (TODO 22a rulings 15, 25).
#
#   scripts/release-candidate.sh -c <candidate-dir> -t <tag> [-k key-file] [-r owner/repo]
#                                [-o out-dir] [-p]
#
#   -c  the unpacked candidate-<revision> artifact of fork-matrix.yml (images, unsigned
#       manifests, SHA256SUMS)
#   -t  the release tag, v<base>-lou-<nn>, or v<base>-lou-<nn>rc[<n>] for a release candidate,
#       which is created as a pre-release: no node fetches one (releases/latest/download skips
#       it), and the firmware page offers it only on request; every image must be of that revision
#   -k  the release key (default ~/.config/mccontrol/release.key); read here and nowhere else
#   -r  the repository the release lives in (default sweden-mesh/MeshCore-lou)
#   -o  where the release's files are assembled (default: release-<tag>/ beside the candidate)
#   -p  upload: create the GitHub release with gh, as a draft. Without it the gh command is
#       printed. A draft is seen by nobody and fetched by no node; publishing it is a separate,
#       deliberate step (the command is printed), since every node with automatic OTA updates
#       fetches a full release the moment it is published.
#
# Refuses, before signing anything, a set that does not hold together: a file that is not
# what SHA256SUMS says, an Observer image without its manifest or a manifest without its
# image, a manifest not named for its variant, an image of another revision, or an Observer
# image that does not carry this key's public half (it could never verify what is signed
# here). An Observer arrc image has, beside its own manifest, an alias for the board's ar
# and rc nodes (scripts/manifest.py): one that leaves either without a manifest is refused.
# Then signs every manifest (scripts/manifest.py sign), verifies each signature back, writes
# and verifies the signed index the web page reads (firmware-index.json), and counts the
# assets against GitHub's limit.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PY="${PYTHON:-python3}"
CAND="" TAG="" KEY="$HOME/.config/mccontrol/release.key" REPO="sweden-mesh/MeshCore-lou" OUT="" PUBLISH=0
while getopts "c:t:k:r:o:p" opt; do
  case "$opt" in
    c) CAND="$OPTARG" ;; t) TAG="$OPTARG" ;; k) KEY="$OPTARG" ;; r) REPO="$OPTARG" ;;
    o) OUT="$OPTARG" ;; p) PUBLISH=1 ;;
    *) sed -n '2,/^set /p' "$0" | sed '$d' >&2; exit 2 ;;
  esac
done
[ -n "$CAND" ] && [ -n "$TAG" ] || { sed -n '2,/^set /p' "$0" | sed '$d' >&2; exit 2; }
CAND="$(cd "$CAND" && pwd)"   # the script works inside it, so a relative path would move
REV=$(echo "$TAG" | grep -oE 'lou-[0-9]+(rc[0-9]*)?$' || true)
[ -n "$REV" ] || { echo "the tag must end in lou-<nn> or lou-<nn>rc[<n>]: $TAG" >&2; exit 2; }
PRE=""
case "$REV" in *rc*) PRE="--prerelease" ;; esac
[ -f "$KEY" ] || { echo "no release key at $KEY" >&2; exit 2; }
OUT="${OUT:-$(dirname "$CAND")/release-$TAG}"
MAX_ASSETS=1000
fail() { echo "REFUSED: $*" >&2; exit 1; }

cd "$CAND"
[ -f SHA256SUMS ] || fail "no SHA256SUMS in $CAND"
sha256sum --quiet -c SHA256SUMS || fail "a file is not what SHA256SUMS says"
listed=$(awk '{print $2}' SHA256SUMS | sed 's/^\*//' | sort)
present=$(ls | grep -v '^SHA256SUMS$' | sort)
[ "$listed" = "$present" ] || fail "the candidate holds files SHA256SUMS does not list, or the reverse"

PUB=$("$PY" "$ROOT/scripts/manifest.py" --pubkey "$KEY")
images=$(ls | grep -E '\.(bin|uf2|zip|hex)$' | grep -v -- '-merged\.bin$')
for img in $images; do
  case "$img" in *-"$REV"-*) ;; *) fail "$img is not $REV" ;; esac
done
for img in $(echo "$images" | grep '_observer_mqtt-.*\.bin$' || true); do
  grep -qa "$PUB" "$img" || fail "$img does not carry the public key of $KEY"
done
for m in *.unsigned.json; do
  [ -e "$m" ] || continue
  f=$("$PY" -c 'import json,sys; print(json.load(open(sys.argv[1]))["fileName"])' "$m")
  [ -f "$f" ] || fail "$m describes $f, which is not in the candidate"
done
# One manifest of its own per Observer image, each named for its variant (so no two are for
# one), and every name a node of the board may ask by answered.
"$PY" "$ROOT/scripts/manifest.py" candidate . >&2 || fail "the manifests do not fit the images"

rm -rf "$OUT"
mkdir -p "$OUT"
cp $images $(ls | grep -- '-merged\.bin$' || true) "$OUT"/
base_url="https://github.com/$REPO/releases/download/$TAG"
for m in *.unsigned.json; do
  [ -e "$m" ] || continue
  variant="${m%.unsigned.json}"
  f=$("$PY" -c 'import json,sys; print(json.load(open(sys.argv[1]))["fileName"])' "$m")
  "$PY" "$ROOT/scripts/manifest.py" sign "$m" "$f" "$base_url/$f" "$KEY" "$OUT/$variant.json" >/dev/null
  "$PY" "$ROOT/scripts/manifest.py" verify "$OUT/$variant.json" "$PUB" >/dev/null \
    || fail "$variant.json did not verify after signing"
done

"$PY" "$ROOT/scripts/manifest.py" index "$OUT" "$TAG" "$base_url" "$KEY" >/dev/null
"$PY" "$ROOT/scripts/manifest.py" verify-index "$OUT/firmware-index.json" "$PUB" >/dev/null \
  || fail "firmware-index.json did not verify after signing"
rows=$("$PY" -c 'import json,sys; print(" ".join(sorted(r["file"] for r in json.load(open(sys.argv[1]))["images"])))' "$OUT/firmware-index.json")
# Companion images (lou-22, `<env>-<version>-<hash>`, no MCU or features) are flashed by USB and
# never fetched by a node: they are release files, not rows of the index the nodes and the page read.
files=$(cd "$OUT" && ls | grep -E '\.(bin|uf2|zip|hex)$' | grep -v '_companion_radio_' | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')
[ "$rows" = "$files" ] || fail "firmware-index.json does not list exactly the release's images"

cd "$OUT"
sha256sum * > SHA256SUMS
count=$(ls | wc -l)
[ "$count" -le "$MAX_ASSETS" ] || fail "$count assets, over GitHub's $MAX_ASSETS per release"
# `|| true`: under pipefail a candidate without manifests, or without aliases, must not stop here.
signed=$({ ls "$CAND"/*.unsigned.json 2>/dev/null || true; } | wc -l)
aliases=$({ grep -l '"aliasOf"' "$CAND"/*.unsigned.json 2>/dev/null || true; } | wc -l)
echo "release $TAG: $count assets in $OUT ($signed signed manifests, $aliases of them aliases, firmware-index.json), key ${PUB:0:12}..."
# A release is a full release: the OTA channel is releases/latest/download, which skips
# pre-releases. A release candidate is a pre-release for that very reason.
cmd=(gh release create "$TAG" --repo "$REPO" --title "$TAG" --notes-file RELEASE_NOTES.md --draft $PRE)
if [ "$PUBLISH" -eq 1 ]; then
  [ -f RELEASE_NOTES.md ] || fail "no RELEASE_NOTES.md in $OUT"
  "${cmd[@]}" ./*
  echo "uploaded as a draft; to publish: gh release edit $TAG --repo $REPO --draft=false"
else
  echo "to upload as a draft: (cd $OUT && ${cmd[*]} ./*)   -- or rerun with -p"
fi
