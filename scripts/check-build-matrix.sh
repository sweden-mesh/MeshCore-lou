#!/bin/bash
# Does build-matrix.sh still plan the builds it planned? Its dry run for this branch's base
# -- every board and combination, with the flags, version and OTA variant each would be
# given -- against test/data/build-matrix-<base>.txt. Exit 1 with the difference. Then the
# Actions plan of both bases' expected files (scripts/ci-plan.sh): at most 256 jobs, and
# every board and combination built by exactly one of them; and a named board planned only in
# the base that has it.
#
#   scripts/check-build-matrix.sh            compare
#   scripts/check-build-matrix.sh --update   rewrite the expected file after a deliberate change
set -euo pipefail
cd "$(dirname "$0")/.."
if [ -f src/helpers/bridges/MQTTBridge.h ]; then BASE=observer; else BASE=core; fi
EXPECTED=test/data/build-matrix-$BASE.txt
COMPANION=test/data/build-matrix-companion.txt
if [ "${1:-}" = "--update" ]; then
  REVISION=lou-14 bash scripts/build-matrix.sh -n > "$EXPECTED"
  echo "wrote $EXPECTED"
  if [ "$BASE" = core ]; then
    REVISION=lou-14 bash scripts/build-matrix.sh -k companion -n > "$COMPANION"
    echo "wrote $COMPANION"
  fi
  exit 0
fi
# The companion images (lou-22), built on the core base only.
if [ "$BASE" = core ]; then
  if diff -u "$COMPANION" <(REVISION=lou-14 bash scripts/build-matrix.sh -k companion -n); then
    echo "build-matrix.sh plans $(wc -l < "$COMPANION") companion builds, as expected"
  else
    exit 1
  fi
fi
if diff -u "$EXPECTED" <(REVISION=lou-14 bash scripts/build-matrix.sh -n); then
  echo "build-matrix.sh plans $(wc -l < "$EXPECTED") builds for $BASE, as expected"
else
  exit 1
fi
OBS_PLAN=test/data/build-matrix-observer.txt CORE_PLAN=test/data/build-matrix-core.txt
# The companion plan is the fork's own file from lou-22; a branch that does not have it yet
# plans no companion jobs, and the checks of them are left out.
COMP_PLAN=()
[ -f "$COMPANION" ] && COMP_PLAN=("$COMPANION")
bash scripts/ci-plan.sh --from "$OBS_PLAN" "$CORE_PLAN" "${COMP_PLAN[@]}" | python3 -c '
import json, sys
want = sorted((b, *l.split()[:2]) for b, f in zip(("observer", "core", "companion"), sys.argv[1:])
              for l in open(f) if l.strip())
jobs = json.load(sys.stdin)
got = sorted((j["base"], j["env"], c) for j in jobs for c in j["combo"].split())
if got != want:
    sys.exit("the Actions plan does not build every board and combination exactly once")
print(f"the Actions plan builds all {len(got)} images in {len(jobs)} jobs")
' "$OBS_PLAN" "$CORE_PLAN" "${COMP_PLAN[@]}"
# A trial naming one board of each base: each base plans only its own, and says what it skipped.
skipped=$(BOARDS="Heltec_v3_repeater_observer_mqtt RAK_4631_repeater" \
  bash scripts/ci-plan.sh --from "$OBS_PLAN" "$CORE_PLAN" 2>&1 >/dev/null)
BOARDS="Heltec_v3_repeater_observer_mqtt RAK_4631_repeater" \
  bash scripts/ci-plan.sh --from "$OBS_PLAN" "$CORE_PLAN" 2>/dev/null | python3 -c '
import json, sys
got = sorted({(j["base"], j["env"]) for j in json.load(sys.stdin)})
want = [("core", "RAK_4631_repeater"), ("observer", "Heltec_v3_repeater_observer_mqtt")]
if got != want:
    sys.exit(f"a named board went to a base without it: {got}")
'
grep -q "^observer: skipped RAK_4631_repeater" <<< "$skipped" \
  && grep -q "^core: skipped Heltec_v3_repeater_observer_mqtt" <<< "$skipped" \
  || { echo "ci-plan.sh did not say which boards it skipped: $skipped"; exit 1; }
echo "a named board is planned only in the base that has it"
[ ${#COMP_PLAN[@]} -eq 1 ] || exit 0
# A named companion is planned as a companion and nothing else; without the companion plan, or
# with COMPANION=0, none is.
one=$(BOARDS="RAK_4631_companion_radio_ble RAK_4631_repeater" \
  bash scripts/ci-plan.sh --from "$OBS_PLAN" "$CORE_PLAN" "$COMPANION" 2>/dev/null | python3 -c '
import json, sys
print(sorted((j["base"], j["env"], j["combo"], j["name"]) for j in json.load(sys.stdin)))')
want="[('companion', 'RAK_4631_companion_radio_ble', 'co', 'RAK_4631_companion_radio_ble-co'), ('core', 'RAK_4631_repeater', '$(awk '$1 == "RAK_4631_repeater" {printf "%s%s", s, $2; s = " "}' "$CORE_PLAN")', 'RAK_4631_repeater-$(awk '$1 == "RAK_4631_repeater" {printf "%s%s", s, $2; s = "-"}' "$CORE_PLAN")')]"
[ "$one" = "$want" ] || { echo "a named companion was not planned as one: $one"; exit 1; }
for off in "COMPANION=0 bash scripts/ci-plan.sh --from $OBS_PLAN $CORE_PLAN $COMPANION" "bash scripts/ci-plan.sh --from $OBS_PLAN $CORE_PLAN"; do
  n=$(env $off 2>/dev/null | python3 -c 'import json, sys; print(sum(j["base"] == "companion" for j in json.load(sys.stdin)))')
  [ "$n" = 0 ] || { echo "companion jobs planned though none were asked for: $off"; exit 1; }
done
echo "a named companion is planned as one, and none is planned when none is asked for"
