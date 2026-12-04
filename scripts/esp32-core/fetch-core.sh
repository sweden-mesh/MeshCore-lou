#!/bin/bash
# Fetch the libraries of lou's ESP32 core as they were built once (build-core.sh) and published as
# a file of a pre-release in sweden-mesh/MeshCore-lou, check the file against the checksum kept
# here, and make the packages directory (package-core.sh):
#
#   scripts/esp32-core/fetch-core.sh <work dir>
#   LOU_ESP32_CORE=<work dir>/packages scripts/build-matrix.sh -k companion ...
#
# A new build of the core gets a new file name and a new checksum in this script: a published file
# is never replaced.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:?usage: fetch-core.sh <work dir>}"
NAME=lou-esp32-core-2.0.17-pm1.tar.xz
SHA256=8f8e9d7fbe7890e6691f87acf2f37f050d00fc114e31980cd7d0efacf05187de
URL="${LOU_ESP32_CORE_URL:-https://github.com/sweden-mesh/MeshCore-lou/releases/download/esp32-core-2.0.17-pm1/$NAME}"

mkdir -p "$WORK"
cd "$WORK"
if [ ! -f "$NAME" ] || ! echo "$SHA256  $NAME" | sha256sum -c --quiet 2>/dev/null; then
  curl -fsSL --retry 3 -o "$NAME.part" "$URL"
  mv "$NAME.part" "$NAME"
fi
echo "$SHA256  $NAME" | sha256sum -c --quiet || { echo "$NAME does not match its checksum" >&2; exit 1; }
rm -rf sdk
tar -xJf "$NAME"
"$HERE/package-core.sh" "$PWD"
