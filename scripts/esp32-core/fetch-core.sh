#!/bin/bash
# Fetch the libraries of lou's ESP32 core as they were built once (build-core.sh) and published as
# a file of a pre-release in sweden-mesh/MeshCore-lou, check the file against the checksum kept
# here, and make the packages directory (package-core.sh):
#
#   scripts/esp32-core/fetch-core.sh <work dir>           S3, C3, classic ESP32 (Arduino-ESP32 2.0.17)
#   scripts/esp32-core/fetch-core.sh <work dir> esp32c6   the C6 (Arduino-ESP32 3.1.3, build-core-c6.sh)
#   LOU_ESP32_CORE=<work dir>/packages scripts/build-matrix.sh -k companion ...
#
# A new build of the core gets a new file name and a new checksum in this script: a published file
# is never replaced.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:?usage: fetch-core.sh <work dir> [esp32c6]}"
case "${2:-}" in
  "")
    NAME=lou-esp32-core-2.0.17-pm1.tar.xz
    SHA256=8f8e9d7fbe7890e6691f87acf2f37f050d00fc114e31980cd7d0efacf05187de
    RELEASE=esp32-core-2.0.17-pm1 ;;
  esp32c6)
    NAME=lou-esp32c6-core-3.1.3-pm1.tar.xz
    SHA256=9a4f341a606239ceb673a7ee198690d1baebc04094df9358fb3abf3779ce0e3a
    RELEASE=esp32-core-c6-3.1.3-pm1 ;;
  *) echo "not a core: $2 (none, or esp32c6)" >&2; exit 2 ;;
esac
URL="${LOU_ESP32_CORE_URL:-https://github.com/sweden-mesh/MeshCore-lou/releases/download/$RELEASE/$NAME}"

mkdir -p "$WORK"
cd "$WORK"
if [ ! -f "$NAME" ] || ! echo "$SHA256  $NAME" | sha256sum -c --quiet 2>/dev/null; then
  curl -fsSL --retry 3 -o "$NAME.part" "$URL"
  mv "$NAME.part" "$NAME"
fi
echo "$SHA256  $NAME" | sha256sum -c --quiet || { echo "$NAME does not match its checksum" >&2; exit 1; }
rm -rf sdk
if [ "${2:-}" = esp32c6 ]; then
  mkdir sdk && tar -xJf "$NAME" -C sdk   # this file holds esp32c6/ and versions.txt at its top
else
  tar -xJf "$NAME"                       # this one holds sdk/
fi
"$HERE/package-core.sh" "$PWD"
