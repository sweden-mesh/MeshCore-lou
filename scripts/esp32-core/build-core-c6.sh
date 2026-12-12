#!/bin/bash
# Build the ESP32-C6's Arduino core libraries with power management on (operator 2026-12-12,
# "10 yes"; L22-X41). The C6 boards build on pioarduino's platform with Arduino-ESP32 3.x, whose
# prebuilt libraries (framework-arduinoespressif32-libs 5.3.0+sha.489d7a2b3a, ESP-IDF 5.3) have
# CONFIG_PM_ENABLE off like the 2.0.17 ones build-core.sh rebuilds for the S3, C3 and classic ESP32.
#
#   scripts/esp32-core/build-core-c6.sh <work dir>
#
# The same method as build-core.sh, on the ESP-IDF 5.3 line: Espressif's library builder at the
# commit the stock libraries name in their versions.txt, ESP-IDF and arduino-esp32 and TinyUSB at
# theirs, and scripts/esp32-core/defconfig.lou_pm_c6 appended to the C6's configuration. The
# component manager's components are resolved by the builder as it was then; versions.txt of the
# result says what came. The result is <work dir>/sdk/esp32c6.
#
# Needs a Python 3.9 to 3.12 that is not a virtual environment, with virtualenv: a directory
# <work dir>/pybin is put first on the PATH when it is there (see build-core.sh). About 10 GB of
# work directory; run it under the machine's heavy-job lock, niced, on two cores.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:?usage: build-core-c6.sh <work dir>}"

# The pins, from the stock libraries' versions.txt.
BUILDER_COMMIT=37d69ca              # lib-builder: master 37d69ca
IDF_BRANCH_PIN=release/v5.3
IDF_PIN=489d7a2b3a                  # esp-idf: release/v5.3 489d7a2b3a
# arduino: the libraries name idf-release/v5.3 4be3af40, a branch since deleted upstream whose
# commit is in no other; the 3.1.3 release (dbfde15b), which the C6's framework package is, instead.
ARDUINO_BRANCH=release/v3.1.x
ARDUINO_PIN=3.1.3
TINYUSB_PIN=5afcfb752               # tinyusb: master 5afcfb752

mkdir -p "$WORK"
cd "$WORK"
WORK="$PWD"
if [ -d "$WORK/pybin" ]; then export PATH="$(readlink -f "$WORK/pybin"):$PATH"; fi
python3 -c 'import sys, virtualenv; sys.exit(0 if (3, 9) <= sys.version_info[:2] <= (3, 12) and sys.prefix == sys.base_prefix else 1)' 2>/dev/null \
  || { echo "python3 must be 3.9 to 3.12, no virtual environment, with virtualenv" >&2; exit 1; }
if [ ! -d esp32-arduino-lib-builder ]; then
  git clone -q https://github.com/espressif/esp32-arduino-lib-builder.git
fi
cd esp32-arduino-lib-builder
git checkout -q "$BUILDER_COMMIT"
git checkout -q -- configs/defconfig.esp32c6 main/idf_component.yml
cat "$HERE/defconfig.lou_pm_c6" >> configs/defconfig.esp32c6

export IDF_BRANCH="$IDF_BRANCH_PIN" IDF_COMMIT="$IDF_PIN" AR_BRANCH="$ARDUINO_BRANCH"
./tools/update-components.sh
./tools/install-arduino.sh
git -C components/arduino reset -q --hard "$ARDUINO_PIN"
git -C components/arduino_tinyusb/tinyusb reset -q --hard "$TINYUSB_PIN"
# The component manager resolves version ranges against today's registry (esp-tflite-micro came
# as a version that needs a newer C++ than ESP-IDF 5.3's compiler): pin every component the stock
# libraries' versions.txt names to exactly that version, and resolve afresh.
STOCK_VERSIONS="${STOCK_VERSIONS:-$HOME/.platformio/packages/framework-arduinoespressif32-libs/versions.txt}"
[ -f "$STOCK_VERSIONS" ] || { echo "the stock libraries' versions.txt is needed: $STOCK_VERSIONS" >&2; exit 1; }
python3 - "$STOCK_VERSIONS" components/arduino/idf_component.yml main/idf_component.yml <<'PY'
import re, sys
pins = {}
for line in open(sys.argv[1]):
    m = re.match(r'^([a-z0-9_-]+)__([A-Za-z0-9_.-]+):\s*(\S+)\s*$', line.strip())
    if m and m.group(1) + '/' + m.group(2) not in pins:   # the first of a name counts
        pins[m.group(1) + '/' + m.group(2)] = m.group(3)
for path in sys.argv[2:]:
    out, cur = [], None
    for line in open(path):
        m = re.match(r'^  ([a-z0-9_-]+/[A-Za-z0-9_.-]+):\s*(\S.*)?$', line)
        if m:
            cur = m.group(1)
            if m.group(2) and cur in pins:   # the short form, name: "version"
                line = '  %s: "==%s"\n' % (cur, pins[cur])
        elif cur in pins and re.match(r'^    version:', line):
            line = '    version: "==%s"\n' % pins[cur]
        elif re.match(r'^\S', line):
            cur = None
        out.append(line)
    open(path, 'w').writelines(out)
    print(path, 'pinned', sum(1 for l in out if '"==' in l))
PY
rm -rf managed_components dependencies.lock
if [ -d esp-idf/.git ]; then
  git -C esp-idf reset -q --hard
  find esp-idf/components -name '*.rej' -o -name '*.orig' | xargs -r rm -f
fi
set +eu
source ./tools/install-esp-idf.sh
if ! command -v cmake >/dev/null || ! command -v ninja >/dev/null; then
  python3 "$IDF_PATH/tools/idf_tools.py" install cmake ninja
  source "$IDF_PATH/export.sh"
fi
set -eu
command -v cmake >/dev/null && command -v ninja >/dev/null || { echo "cmake and ninja are needed" >&2; exit 1; }

echo "=== esp32c6: $(date '+%F %T')"
./build.sh -s -t esp32c6
R=out/tools/esp32-arduino-libs/esp32c6
grep -q '^CONFIG_PM_ENABLE=y' "$R/sdkconfig" || { echo "esp32c6: power management is not in the result" >&2; exit 1; }
mkdir -p "$WORK/sdk"
rm -rf "$WORK/sdk/esp32c6"
cp -a "$R" "$WORK/sdk/esp32c6"
cp -a out/tools/esp32-arduino-libs/versions.txt "$WORK/sdk/versions.txt" 2>/dev/null || true
echo "=== esp32c6 done: $(date '+%F %T')"
