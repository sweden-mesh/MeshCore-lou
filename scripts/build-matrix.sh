#!/bin/bash
# Build every combination of the fork's features for every board of this branch's base,
# named so a web page and an OTA channel can find the right image (TODO 22a, rulings 8, 9).
#
#   scripts/build-matrix.sh [-k companion] [-c "ar rc arrc"] [-b "env ..."] [-r lou-14] [-o DIR] [-n]
#
#   -k  kind: repeater (default) or companion. A companion image (lou-22) is one per board,
#       combination `co`, boards from scripts/boards-companion.txt, built on the core base. Its
#       version is <base version>-<revision> with no MCU or combination in it: the app is shown
#       20 characters of it, so the name of the release must come first.
#       With LOU_ESP32_CORE=<packages dir> in the environment (scripts/esp32-core/fetch-core.sh
#       makes one), the ESP32 companions are built against lou's core, which has the chip's
#       power management compiled in; without it they are built against the stock core, where
#       the cpu and light power switches change nothing.
#   -c  combinations, the codes as/ar/rc run together in that order. Default (lou-22, operator
#       2026-12-02): asarrc, the one full image a board gets (each feature is off until a setting
#       switches it on); on fork/core the boards in SMALL, which it does not fit, get asar and
#       asrc instead. rc without the Observer is mesh only.
#   -b  boards (env names). Default: every *_repeater_observer_mqtt env on fork/observer,
#       scripts/boards-core.txt on fork/core. "all": every *_repeater_observer_mqtt env on
#       fork/observer, every *_repeater env on fork/core -- the sweep for which boards fit.
#   -r  the revision, lou-<nn> (default: $REVISION, else lou-14).
#   -o  where the images go (default: .pio/matrix/, which git ignores).
#   -n  dry run: print what each build would be given, one line per build, and build nothing.
#
# Per board and combination: the feature switches as -D flags (never an ini edit),
#   FIRMWARE_VERSION = <mcu>-<base version>-<revision>-<features>   (build.sh adds -<hash>)
#   OTA_VARIANT      = <env>-<features>     the manifest this image asks its channel for
# and build.sh build-firmware. The images keep build.sh's names,
# <env>-<mcu>-v1.17.1-lou-14-<features>-<hash>.bin. Each Observer image also gets
# <OTA_VARIANT>.unsigned.json, its manifest without signatures (scripts/manifest.py), and the
# Observer's full image (asarrc from lou-22, arrc in lou-21) an alias manifest for each of ar, rc
# and arrc this run does not build: the board's nodes on those images ask for <env>-ar.json,
# <env>-rc.json and <env>-arrc.json, and are answered with the full image. Images without the Observer bridge have no pull OTA, and
# their OTA_VARIANT goes unused.
#
# An Observer image carries two update addresses: the latest full release, which it follows
# by default and as `ota branch prod`, and from lou-21 the release tagged beta, which
# `ota branch beta` points it at, so a release can be taken by a few nodes before every node
# is offered it. OTA_MANIFEST_BASE_URL, _STABLE_URL and _DEV_URL in the environment win. Each
# image built is read back (scripts/verify_ota_channel.py) and fails without the two.
#
# A failed build is retried once -- on the small host a link killed for memory is the usual
# cause -- and a second failure is listed at the end and makes the exit status 1; the
# board is then left to CI.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

COMBOS="" BOARDS="" REV="${REVISION:-lou-14}" OUT=".pio/matrix" DRY=0 KIND=repeater
while getopts "k:c:b:r:o:n" opt; do
  case "$opt" in
    k) KIND="$OPTARG" ;;
    c) COMBOS="$OPTARG" ;;
    b) BOARDS="$OPTARG" ;;
    r) REV="$OPTARG" ;;
    o) OUT="$OPTARG" ;;
    n) DRY=1 ;;
    *) sed -n '2,/^set /p' "$0" | sed '$d' >&2; exit 2 ;;
  esac
done

if [ -f src/helpers/bridges/MQTTBridge.h ]; then BASE=observer; else BASE=core; fi
case "$KIND" in repeater|companion) ;; *) echo "kind must be repeater or companion, not '$KIND'" >&2; exit 2 ;; esac
if [ "$KIND" = companion ]; then
  [ "$BASE" = core ] || { echo "companion images are built on the core base" >&2; exit 2; }
  [ -n "$COMBOS" ] || COMBOS="co"
  [ -n "$BOARDS" ] || BOARDS=$(sed -e 's/#.*//' -e 's/[[:space:]]*$//' scripts/boards-companion.txt | grep -v '^$')
fi
# The STM32WLE5 boards (229 376 B of flash): asarrc is 15-23 KB over even trimmed; asar and asrc
# fit with every trim below (93.5-98.1 % of flash, sweep 2026-12-02).
SMALL="${SMALL-RAK_3x72_repeater Tiny_Relay_repeater wio-e5_repeater wio-e5-mini_repeater}"
DEFAULT_COMBOS=0
if [ -z "$COMBOS" ]; then
  DEFAULT_COMBOS=1
  if [ "$BASE" = observer ]; then COMBOS="asarrc"; else COMBOS="asarrc asar asrc"; fi
fi
# The default set: asarrc for a board, or asar and asrc for a board in SMALL, never both.
skip_default() {
  [ "$KIND" = repeater ] || return 1
  [ $DEFAULT_COMBOS -eq 1 ] || return 1
  case " $SMALL " in *" $1 "*) [ "$2" = asarrc ] ;; *) [ "$2" != asarrc ] ;; esac
}
if [ -z "$BOARDS" ]; then
  if [ "$BASE" = observer ]; then
    BOARDS=$(bash build.sh list | awk '{print $1}' | grep '_repeater_observer_mqtt$' | LC_ALL=C sort)
  else
    BOARDS=$(sed -e 's/#.*//' -e 's/[[:space:]]*$//' scripts/boards-core.txt | grep -v '^$')
  fi
fi
if [ "$BOARDS" = all ]; then
  [ "$BASE" = observer ] && pattern='_repeater_observer_mqtt$' || pattern='_repeater$'
  BOARDS=$(bash build.sh list | awk '{print $1}' | grep "$pattern" | LC_ALL=C sort)
fi
echo "$REV" | grep -qE '^lou-[0-9]+(rc[0-9]*)?$' || { echo "revision must be lou-<nn> or lou-<nn>rc[<n>], not '$REV'" >&2; exit 2; }
[ "$KIND" = companion ] && VERSION_FILE=examples/companion_radio/MyMesh.h || VERSION_FILE=examples/simple_repeater/MyMesh.h
BASE_VERSION=$(grep -m1 -oE 'FIRMWARE_VERSION +"v[0-9.]+"' "$VERSION_FILE" | grep -oE 'v[0-9.]+')

# build.sh bakes these in; the first is its own default, named here to check the image by.
export OTA_MANIFEST_BASE_URL="${OTA_MANIFEST_BASE_URL:-https://github.com/sweden-mesh/MeshCore-lou/releases/latest/download}"
export OTA_MANIFEST_BASE_STABLE_URL="${OTA_MANIFEST_BASE_STABLE_URL:-$OTA_MANIFEST_BASE_URL}"
export OTA_MANIFEST_BASE_DEV_URL="${OTA_MANIFEST_BASE_DEV_URL:-https://github.com/sweden-mesh/MeshCore-lou/releases/download/beta}"

# The -D flags for a combination; the codes must be known and in the fixed order, so one
# combination never has two names.
flags_for() {
  local combo="$1" rest="$1" flags=""
  case "${PLATFORMIO_BUILD_FLAGS:-}" in *LOU_TEST_COMMANDS*|*LOU_BOOT_TIMES*) echo "LOU_TEST_COMMANDS and LOU_BOOT_TIMES are for bench images built by hand, never by this script" >&2; exit 1 ;; esac
  if [ "$KIND" = companion ]; then
    [ "$combo" = co ] || return 1
    echo "-DLOU_COMPANION=1 -DENABLE_USB_INTERFACE=1"
    return 0
  fi
  while [ -n "$rest" ]; do
    case "${rest:0:2}" in
      as) flags="$flags -DWITH_AUTO_SCOPE=1" ;;
      ar) flags="$flags -DWITH_AUTO_REPLY=1" ;;
      rc) flags="$flags -DWITH_MQTT_COMMAND=1" ;;
      *) return 1 ;;
    esac
    rest="${rest:2}"
  done
  case "$combo" in as|ar|rc|asar|asrc|arrc|asarrc) ;; *) return 1 ;; esac
  echo "${flags# }"
}

# Boards whose Observer variant ships with debug logging on are built quiet: DISABLE_DEBUG=1
# undefines MESH_DEBUG and the rest, and -UMQTT_DEBUG the Observer's own (ruling 21).
QUIET_ENVS="${QUIET_ENVS:-Xiao_S3_WIO_repeater_observer_mqtt}"

# Images that do not fit their board, as <env>-<combination>: never planned and never built.
# wio-e5-mini (STM32WLE5, 229 376 B of flash): arrc is 5 584 B over since lou-20; ar and rc fit.
# On MeshCore 1.19 (lou-22) its asrc is 3 632 B over even with every optional part left out
# (measured 2026-12-11 at 057df6c3): the board gets asar only.
NO_FIT="${NO_FIT-wio-e5-mini_repeater-arrc wio-e5-mini_repeater-asrc}"
# Images the reporting ladder (lou-21) does not fit, built with NO_FORK_LADDER: they announce by
# flood every 23 hours. The STM32WLE5 arrc images were 1.8 KB over with it; rc fits.
NO_LADDER="${NO_LADDER-RAK_3x72_repeater-arrc Tiny_Relay_repeater-arrc wio-e5_repeater-arrc RAK_3x72_repeater-asar RAK_3x72_repeater-asrc Tiny_Relay_repeater-asar Tiny_Relay_repeater-asrc wio-e5_repeater-asar wio-e5_repeater-asrc wio-e5-mini_repeater-asar wio-e5-mini_repeater-asrc}"
# Images upkeep (lou-21, docs/upkeep.md) does not fit even then, built with NO_FORK_UPKEEP as well:
# 1 272 B were free in each, upkeep is about 3.3 KB.
NO_UPKEEP="${NO_UPKEEP-RAK_3x72_repeater-arrc Tiny_Relay_repeater-arrc wio-e5_repeater-arrc RAK_3x72_repeater-asar RAK_3x72_repeater-asrc Tiny_Relay_repeater-asar Tiny_Relay_repeater-asrc wio-e5_repeater-asar wio-e5_repeater-asrc wio-e5-mini_repeater-asar wio-e5-mini_repeater-asrc}"
# Images the owner's mesh clock (lou-21, L21-I5) does not fit, built with NO_FORK_MESH_CLOCK:
# the Wio-E5 mini's rc was 704 B over with it.
NO_MESH_CLOCK="${NO_MESH_CLOCK-wio-e5-mini_repeater-rc RAK_3x72_repeater-asar RAK_3x72_repeater-asrc Tiny_Relay_repeater-asar Tiny_Relay_repeater-asrc wio-e5_repeater-asar wio-e5_repeater-asrc wio-e5-mini_repeater-asar wio-e5-mini_repeater-asrc}"
# ... and the retransmit rules (L21-I3), built with NO_FORK_RETX: 1 256 B over with them.
NO_RETX="${NO_RETX-wio-e5-mini_repeater-rc RAK_3x72_repeater-asar RAK_3x72_repeater-asrc Tiny_Relay_repeater-asar Tiny_Relay_repeater-asrc wio-e5_repeater-asar wio-e5_repeater-asrc wio-e5-mini_repeater-asar wio-e5-mini_repeater-asrc}"
# ... and the forwarding filter (L21-I4), built with NO_FORK_FILTER: 3 040 B over with it.
NO_FILTER="${NO_FILTER-wio-e5-mini_repeater-rc RAK_3x72_repeater-asar RAK_3x72_repeater-asrc Tiny_Relay_repeater-asar Tiny_Relay_repeater-asrc wio-e5_repeater-asar wio-e5_repeater-asrc wio-e5-mini_repeater-asar wio-e5-mini_repeater-asrc}"
# Images `at` (lou-23, L23-3) does not fit, built with NO_FORK_AT: the asrc images were 1 408 B
# (RAK3x72, Tiny Relay) and 1 472 B (Wio-E5) over with it; without it 1 764 B are free.
NO_AT="${NO_AT-RAK_3x72_repeater-asrc Tiny_Relay_repeater-asrc wio-e5_repeater-asrc}"
# Images the triggers (`trigger test`, `trigger private`) do not fit, built with NO_FORK_TRIGGER:
# the Wio-E5 mini's asar was 1 296 B over with them on lou-23 (staged writes, L23-1); 896 B free
# without. It still answers every test.
NO_TRIGGER="${NO_TRIGGER-wio-e5-mini_repeater-asar}"

for combo in $COMBOS; do
  flags_for "$combo" >/dev/null || { echo "not a combination for $BASE: '$combo'" >&2; exit 2; }
done

mkdir -p "$OUT"
LOGS="$OUT/logs"
mkdir -p "$LOGS"
failed=""
n=0
total=0
for combo in $COMBOS; do
  for env in $BOARDS; do
    case " $NO_FIT " in *" $env-$combo "*) continue ;; esac
    skip_default "$env" "$combo" || total=$((total + 1))
  done
done
for combo in $COMBOS; do
  flags=$(flags_for "$combo")
  for env in $BOARDS; do
    variant="$env-$combo"
    case " $NO_FIT " in *" $variant "*) continue ;; esac
    skip_default "$env" "$combo" && continue
    n=$((n + 1))
    quiet=""
    case " $QUIET_ENVS " in *" $env "*) quiet=1 ;; esac
    extra="${quiet:+ -UMQTT_DEBUG}"
    # A companion's USB port carries the app's frames: no debug text may be written to it, and
    # 37 of upstream's Bluetooth envs log there (BLE_DEBUG_LOGGING). The logging switches are
    # undefined one by one: build.sh's DISABLE_DEBUG also removes CFG_DEBUG, without which the
    # nRF52 core does not compile.
    if [ "$KIND" = companion ]; then
      quiet=""
      extra=" -UMESH_DEBUG -UMESH_PACKET_LOGGING -UBLE_DEBUG_LOGGING -UWIFI_DEBUG_LOGGING -UETHERNET_DEBUG_LOGGING -UBRIDGE_DEBUG -UGPS_NMEA_DEBUG -DCORE_DEBUG_LEVEL=0"
    fi
    case " $NO_LADDER " in *" $variant "*) extra="$extra -DNO_FORK_LADDER=1" ;; esac
    case " $NO_UPKEEP " in *" $variant "*) extra="$extra -DNO_FORK_UPKEEP=1" ;; esac
    case " $NO_MESH_CLOCK " in *" $variant "*) extra="$extra -DNO_FORK_MESH_CLOCK=1" ;; esac
    case " $NO_RETX " in *" $variant "*) extra="$extra -DNO_FORK_RETX=1" ;; esac
    case " $NO_FILTER " in *" $variant "*) extra="$extra -DNO_FORK_FILTER=1" ;; esac
    case " $NO_AT " in *" $variant "*) extra="$extra -DNO_FORK_AT=1" ;; esac
    case " $NO_TRIGGER " in *" $variant "*) extra="$extra -DNO_FORK_TRIGGER=1" ;; esac
    if [ $DRY -eq 1 ]; then
      if [ "$KIND" = companion ]; then
        echo "$env $combo flags='$flags$extra' version=$BASE_VERSION-$REV variant=$variant"
      else
        echo "$env $combo flags='$flags$extra' version=<mcu>-$BASE_VERSION-$REV-$combo variant=$variant${quiet:+ quiet}"
      fi
      continue
    fi
    # `|| true` is load-bearing under pipefail: no match must reach the check below.
    mcu=$(PLATFORMIO_BUILD_FLAGS="$flags" pio run -e "$env" -t envdump 2>"$LOGS/$variant.log" \
          | grep -oE "'BOARD_MCU': '[^']+'" | head -1 | cut -d"'" -f4 || true)
    if [ -z "$mcu" ]; then
      echo "[$n/$total] $variant - SKIPPED, could not read BOARD_MCU (see $LOGS/$variant.log)"
      failed="$failed $variant"
      continue
    fi
    version="$mcu-$BASE_VERSION-$REV-$combo"
    [ "$KIND" = companion ] && version="$BASE_VERSION-$REV"
    ok=0
    for attempt in 1 2; do
      echo "[$n/$total] $variant ($mcu)${quiet:+, debug off}$([ $attempt -eq 2 ] && echo ", retry")"
      # An ESP32 companion is built against lou's core (power management on) when LOU_ESP32_CORE
      # names its packages directory (scripts/esp32-core); everything else uses the stock packages.
      packages="${PLATFORMIO_PACKAGES_DIR:-}"
      if [ "$KIND" = companion ] && [ -n "${LOU_ESP32_CORE:-}" ]; then
        case "$mcu" in esp32*) packages="$LOU_ESP32_CORE" ;; esac
      fi
      if DISABLE_DEBUG="${quiet:-${DISABLE_DEBUG:-}}" PLATFORMIO_BUILD_FLAGS="$flags$extra" \
         FIRMWARE_VERSION="$version" OTA_VARIANT="$variant" \
         env ${packages:+"PLATFORMIO_PACKAGES_DIR=$packages"} \
         bash build.sh build-firmware "$env" > "$LOGS/$variant.log" 2>&1; then
        ok=1; break
      fi
    done
    if [ $ok -eq 0 ]; then
      echo "         FAILED twice, left to CI: $LOGS/$variant.log"
      failed="$failed $variant"
      continue
    fi
    # RAM and flash as PlatformIO reports them: "<used> <of>" bytes each, for the sweep. An
    # ESP32 build reports twice (build.sh builds the merged image too); the first is the image.
    sed -nE 's/^(RAM|Flash):.*used ([0-9]+) bytes from ([0-9]+) bytes.*/\2 \3/p' "$LOGS/$variant.log" \
      | head -2 | tr '\n' ' ' > "$LOGS/$variant.size"
    # And the framework the image was built against, as PlatformIO names it: lou's ESP32 core says
    # `+lou` in its version, so the report shows which core every ESP32 image got (L22-X11).
    sed -nE 's/^ - framework-[A-Za-z0-9_-]+ @ ([^ ]+).*/\1/p' "$LOGS/$variant.log" | head -1 >> "$LOGS/$variant.size"
    cp out/"$env"-*.bin out/"$env"-*.uf2 out/"$env"-*.zip out/"$env"-*.hex "$OUT"/ 2>/dev/null || true
    # The manifest the image will ask for, unsigned: the signatures are added on the
    # release host and nowhere else (scripts/manifest.py, docs/ota.md).
    if [[ "$env" == *_observer_mqtt ]]; then
      img=$(ls out/"$env"-*.bin 2>/dev/null | grep -v -- -merged | head -1)
      ver=$(basename "$img" .bin); ver="${ver#$env-}"
      python3 scripts/manifest.py unsigned "$img" "$variant" "$combo" "$ver" "$BASE_VERSION" \
        "${FIRMWARE_BUILD_NUMBER:-0}" "out/$env.partsig" "$OUT/$variant.unsigned.json" \
        || failed="$failed $variant(manifest)"
      # the full image answers for every older combination this run does not build: ar and rc
      # (up to lou-20), arrc (lou-21)
      if [ "$combo" = asarrc ] || [ "$combo" = arrc ]; then
        for old in ar rc arrc; do
          [ "$old" = "$combo" ] && continue
          case " $COMBOS " in *" $old "*) continue ;; esac
          python3 scripts/manifest.py alias "$OUT/$variant.unsigned.json" "$old" \
            "$OUT/$env-$old.unsigned.json" || failed="$failed $env-$old(alias)"
        done
      fi
      python3 scripts/verify_ota_channel.py --expect prod --no-compat "$img" >> "$LOGS/$variant.log" 2>&1 \
        || failed="$failed $variant(update-address)"
    fi
  done
done

[ $DRY -eq 1 ] && exit 0
echo
if [ -n "$failed" ]; then
  echo "FAILED:$failed"
  exit 1
fi
echo "all $total builds in $OUT/"
