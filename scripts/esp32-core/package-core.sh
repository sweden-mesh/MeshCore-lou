#!/bin/bash
# Put the libraries build-core.sh made into a PlatformIO packages directory, so an ESP32 companion
# image can be built against lou's core with no change to platformio.ini:
#
#   scripts/esp32-core/package-core.sh <work dir>
#   PLATFORMIO_PACKAGES_DIR=<work dir>/packages pio run -e <an ESP32 companion env>
#
# <work dir>/packages gets a link to every package PlatformIO has installed, except the Arduino
# framework: that one is a copy of the stock package with tools/sdk/<target> replaced for each
# target found in <work dir>/sdk. Its version gains "+lou" so a build log shows which core it used.
# A target that was not built keeps the stock libraries.
set -euo pipefail

WORK="${1:?usage: package-core.sh <work dir>}"
STOCK="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"
FRAMEWORK=framework-arduinoespressif32
[ -d "$STOCK/$FRAMEWORK" ] || { echo "no stock $FRAMEWORK in $STOCK: build any ESP32 env once first" >&2; exit 1; }
[ -d "$WORK/sdk" ] || { echo "no $WORK/sdk: run build-core.sh first" >&2; exit 1; }

OUT="$WORK/packages"
rm -rf "$OUT"
mkdir -p "$OUT"
for package in "$STOCK"/*; do
  name="$(basename "$package")"
  [ "$name" = "$FRAMEWORK" ] || ln -s "$package" "$OUT/$name"
done
cp -a "$STOCK/$FRAMEWORK" "$OUT/$FRAMEWORK"
built=""
for target in esp32s3 esp32c3 esp32; do
  [ -d "$WORK/sdk/$target" ] || continue
  grep -q '^CONFIG_PM_ENABLE=y' "$WORK/sdk/$target/sdkconfig" || { echo "$target: not built with power management" >&2; exit 1; }
  rm -rf "$OUT/$FRAMEWORK/tools/sdk/$target"
  cp -a "$WORK/sdk/$target" "$OUT/$FRAMEWORK/tools/sdk/$target"
  built="$built $target"
done
[ -n "$built" ] || { echo "no target in $WORK/sdk" >&2; exit 1; }
python3 - "$OUT/$FRAMEWORK/package.json" "$built" <<'PY'
import json, sys
path, built = sys.argv[1], sys.argv[2].split()
package = json.load(open(path))
package["version"] = package["version"].split("+")[0] + "+lou." + ".".join(built)
package["description"] += " (lou: power management on for " + ", ".join(built) + ")"
json.dump(package, open(path, "w"), indent=2)
# PlatformIO prints the version of its own record of the package, not package.json's.
import os
record = os.path.join(os.path.dirname(path), ".piopm")
if os.path.exists(record):
    meta = json.load(open(record))
    meta["version"] = package["version"]
    json.dump(meta, open(record, "w"))
PY
echo "packages for lou's core in $OUT (power management:$built)"
