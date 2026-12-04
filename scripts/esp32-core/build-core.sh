#!/bin/bash
# Build the ESP32 Arduino core's prebuilt libraries with power management on (lou-22, operator
# 2026-12-04: "Build our own core"), for the ESP32 companion images. The stock core
# (framework-arduinoespressif32 3.20017, Arduino-ESP32 2.0.17 on ESP-IDF v4.4.7) is built with
# CONFIG_PM_ENABLE off, so esp_pm_configure() is refused and neither processor scaling nor
# automatic light sleep can work on it.
#
#   scripts/esp32-core/build-core.sh <work dir> <target> [<target> ...]
#
#   work dir  where Espressif's library builder, ESP-IDF and the build go (about 10 GB; not in
#             the repository)
#   target    esp32s3 | esp32c3 | esp32
#
# What it does: Espressif's own builder (esp32-arduino-lib-builder, release/v4.4) at a pinned
# commit, ESP-IDF and every component at the commits the stock core names in its
# tools/sdk/versions.txt, and one change: scripts/esp32-core/defconfig.lou_pm appended to the
# builder's common configuration. The result is <work dir>/sdk/<target>, which package-core.sh puts
# into a copy of the stock framework package.
#
# Runs for a long time (an hour or more a target on two cores). Run it under the machine's
# heavy-job lock, niced, on two cores.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:?usage: build-core.sh <work dir> <target> [<target> ...]}"
shift
[ $# -ge 1 ] || { echo "name at least one target: esp32s3, esp32c3 or esp32" >&2; exit 2; }

# The pins: the builder, and what the stock core was built from (its versions.txt).
BUILDER_COMMIT=3eb9cb0
IDF_PIN=38eeba213a                  # ESP-IDF v4.4.7
ARDUINO_BRANCH=release/v2.x         # arduino-esp32's 2.x line ...
ARDUINO_PIN=d75795f5                # ... at the commit of the stock core
CAMERA_PIN=f0bb429
LITTLEFS_PIN=41873c2
DSP_PIN=9b4a8b4
TINYUSB_PIN=a0e5626bc

mkdir -p "$WORK"
cd "$WORK"
WORK="$PWD"
# ESP-IDF 4.4's installer wants Python 3.8 to 3.11 with virtualenv, and not a virtual environment
# itself; a newer system Python (or one the distribution manages) will not do. A directory
# <work dir>/pybin is put first on the PATH when it is there. With uv:
#   uv python install 3.10
#   P=$(uv python find 3.10) && uv pip install --python "$P" --break-system-packages virtualenv "setuptools<70" wheel
#   ln -s "$(dirname "$(readlink -f "$P")")" <work dir>/pybin
# (The link is resolved: a standalone Python finds its libraries from where it really is.)
if [ -d "$WORK/pybin" ]; then export PATH="$(readlink -f "$WORK/pybin"):$PATH"; fi
python3 -c 'import sys, virtualenv; sys.exit(0 if (3, 8) <= sys.version_info[:2] <= (3, 11) and sys.prefix == sys.base_prefix else 1)' 2>/dev/null \
  || { echo "python3 must be 3.8 to 3.11, no virtual environment, with virtualenv (see the comment in this script)" >&2; exit 1; }
if [ ! -d esp32-arduino-lib-builder ]; then
  git clone -q https://github.com/espressif/esp32-arduino-lib-builder.git
fi
cd esp32-arduino-lib-builder
git checkout -q "$BUILDER_COMMIT"
git checkout -q -- configs/defconfig.common
cat "$HERE/defconfig.lou_pm" >> configs/defconfig.common

export IDF_COMMIT="$IDF_PIN" AR_BRANCH="$ARDUINO_BRANCH"
./tools/update-components.sh
# The builder takes these at whatever their branch holds today: back to the stock core's.
git -C components/arduino reset -q --hard "$ARDUINO_PIN"
git -C components/esp32-camera reset -q --hard "$CAMERA_PIN"
git -C components/esp_littlefs reset -q --hard "$LITTLEFS_PIN"
git -C components/esp_littlefs submodule update -q --init --recursive
git -C components/espressif__esp-dsp reset -q --hard "$DSP_PIN"
git -C components/arduino_tinyusb/tinyusb reset -q --hard "$TINYUSB_PIN"

# ESP-IDF and its toolchains (into ~/.espressif), then the environment for this shell.
# The builder patches ESP-IDF on every run: start each run from the unpatched tree, or the patch
# is refused the second time.
if [ -d esp-idf/.git ]; then
  git -C esp-idf reset -q --hard
  find esp-idf/components -name '*.rej' -o -name '*.orig' | xargs -r rm -f
fi
set +eu
source ./tools/install-esp-idf.sh
# cmake and ninja: ESP-IDF's own copies when the machine has none, then the environment again so
# that they are on the PATH.
if ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
  python3 "$IDF_PATH/tools/idf_tools.py" install cmake ninja
  source "$IDF_PATH/export.sh"
fi
set -eu
command -v cmake >/dev/null && command -v ninja >/dev/null || { echo "cmake and ninja are needed" >&2; exit 1; }

for target in "$@"; do
  case "$target" in esp32s3|esp32c3|esp32) ;; *) echo "not a target: $target" >&2; exit 2 ;; esac
  echo "=== $target: $(date '+%F %T')"
  ./build.sh -s -t "$target"
  grep -q '^CONFIG_PM_ENABLE=y' "out/tools/sdk/$target/sdkconfig" || { echo "$target: power management is not in the result" >&2; exit 1; }
  # build.sh empties out/ at the start of every target: keep each result beside it.
  mkdir -p "$WORK/sdk"
  rm -rf "$WORK/sdk/$target"
  cp -a "out/tools/sdk/$target" "$WORK/sdk/$target"
  cp -a out/tools/sdk/versions.txt "$WORK/sdk/versions.txt"
  echo "=== $target done: $(date '+%F %T')"
done
