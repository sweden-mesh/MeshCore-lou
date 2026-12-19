# The fork's features and how they combine

This fork adds three features to MeshCore's repeater. Each is chosen when an image is built, and
any combination of them builds from the same tree. From lou-22 every board is released as one
image with all three, `asarrc`, where it fits (operator 2026-12-02); in it each feature is off
until a setting switches it on.

| code | switch | feature | docs |
|---|---|---|---|
| `as` | `WITH_AUTO_SCOPE` | auto-scope: the repeater declares the region its companions should use, answers their requests and beacons it (lou-22) | [auto-scope-guide.md](auto-scope-guide.md), [auto_scope.md](auto_scope.md) |
| `ar` | `WITH_AUTO_REPLY` | auto-reply: the regional test channel, private tests, `trigger test` | [autoreply.md](autoreply.md) |
| `rc` | `WITH_MQTT_COMMAND` | remote command: signed commands and results over MQTT and the mesh; without the Observer bridge over the mesh only | [mqtt-control.md](mqtt-control.md) |

What each release builds:

| base | boards | lou-20 | lou-21 | lou-22 |
|---|---|---|---|---|
| Observer (`fork/observer`) | 33 ESP32 repeater boards | `ar`, `rc`, `arrc` | `arrc` | `asarrc` |
| core MeshCore (`fork/core`) | 89 boards (`scripts/boards-core.txt`) | `ar`, `rc`, `arrc` | `ar`, `rc`, `arrc` | `asarrc` |
| core MeshCore | the 4 STM32WLE5 boards: RAK3x72, Tiny Relay, Wio-E5, Wio-E5 mini | `ar`, `rc`, `arrc` (not the Wio-E5 mini) | the same | `asar` and `asrc` (the Wio-E5 mini `asar` only: `asrc` is 3 632 B over on 1.19) |

The STM32WLE5 boards have 229 376 bytes of flash. `asarrc` is 15-23 KB over even with every
optional part left out; `asar` and `asrc` fit (93.5-98.1 % of flash) when built without the
reporting ladder, upkeep, the owner's mesh clock, the retransmit rules and the forwarding filter
(`scripts/build-matrix.sh`, the `SMALL` boards). From lou-23 their `asrc` images are built without
`at` as well (`NO_FORK_AT`, 1.4-1.5 KB over with it), and the Wio-E5 mini's `asar` without the two
triggers (`NO_FORK_TRIGGER`, 1 296 B over with them): it still answers every test, it only cannot
send one.

An Observer node on an older image reaches the full image by its ordinary update, through an alias
manifest: a node on `ar` or `rc` (up to lou-20) or `arrc` (lou-21) asks for its own combination
and is given `asarrc`, and the feature it lacked starts switched off ([ota.md](ota.md), owner's
ruling 2026-11-25). A node without Wi-Fi is updated by cable or Bluetooth and simply takes the new
file.

Every Observer image also carries signed pull OTA; a core image has none. Room-server images are not
built (TODO 22a ruling 14). Companion images ([companion.md](companion.md): what a lou companion adds, its defaults and
its cost in flash) are built from lou-22, on the core base: one per board
in `scripts/boards-companion.txt`, combination `co`, by `scripts/build-matrix.sh -k companion`. A
companion's version is `<MeshCore version>-<revision>` (`v1.19.0-lou-22`), without the MCU and the
combination a repeater's has: the app is shown 20 characters of it. A companion image serves
Bluetooth and USB from one file (`ENABLE_USB_INTERFACE` on the Bluetooth env, debug text off so the
serial port carries frames only), one app at a time: the connection that last connected or last
sent a frame is the one answered (`src/helpers/SerialTakeover.h`). Wi-Fi is in the image on the
boards where MeshCore 1.19 puts it in the Bluetooth env itself (13 of the 93, the Heltec V3 and V4
among them): it stays off until an SSID is set (`set wifi.ssid`, `set wifi.pwd`, then a restart;
`set wifi.enabled 0` switches it off again), and the fork adds it to no other board.

A core image also carries RX power saving, from IoTThinks' PowerSaving 18: the radio sleeps
between short listening windows, off until `set radio.rxps` switches it on (on `fork/core`,
`docs/rx-power-saving.md`). An Observer image does not: its Wi-Fi draws far more than the radio.

Every image of this fork carries upkeep from lou-21 ([upkeep.md](upkeep.md)), except the small
STM32WLE5 images: a battery cut-off for forwarding, on by default; a radio watchdog in the images
without Wi-Fi; a random spread on the node's own flood advert; and a per-sender advert limit, off
by default.

An image says which combination it is in its version, which `ver` reports and every status
publish carries: `<mcu>-v1.18.0-lou-<nn>-<features>-<hash>`, for example
`esp32s3-v1.18.0-lou-15-arrc-1a2b3c4d` -- the image file's name; inside an Observer image
`build.sh` adds the base's own `-observer` before the hash (`forkFeaturesOfVersion` reads
either). The revision
`lou-<nn>` continues the `ar-<nn>` counter of the releases before the split.

A combination is named by its codes run together in that fixed order: `as`, `ar`, `rc`, `asar`,
`asrc`, `arrc`, `asarrc`. `rc` without the Observer's MQTT bridge is mesh
only: signed commands over the mesh road and nothing else (`FORK_UPLINK`,
[mqtt-control.md](mqtt-control.md), "Mesh only").

Signed pull OTA ([ota.md](ota.md)) is not a feature: every Observer image of this fork
carries it, because an image that pulled from another channel would replace itself with one
that has none of its features.

## Building one combination

The switches are passed by the build script, never written into a variant's
`platformio.ini`, so every board builds every combination unchanged.
`scripts/build-matrix.sh` builds what the base it runs on releases (`arrc` for the 33
Observer boards on `fork/observer`, `ar rc arrc` × `scripts/boards-core.txt` on `fork/core`),
or the combinations and boards named with `-c` and `-b`:

```sh
scripts/build-matrix.sh -c arrc -b Heltec_v3_repeater_observer_mqtt    # one image
scripts/build-matrix.sh -n                                             # the plan, nothing built
```

Each image is `<env>-<mcu>-v1.18.0-lou-<nn>-<features>-<hash>.bin` and asks its channel for the
manifest `<env>-<features>.json` (`OTA_VARIANT`). The manifest must name the node's own variant
and features. An Observer `arrc` image also gets two alias manifests, `<env>-ar.json` and
`<env>-rc.json`, which offer it to the board's nodes on `ar` and `rc` ([ota.md](ota.md)).
`scripts/check-build-matrix.sh` compares the plan with `test/data/build-matrix-<base>.txt`.
The whole matrix runs in GitHub Actions, `.github/workflows/fork-matrix.yml`, started by hand
with the two refs and the revision: the host suites per combination, then one job per Observer
image and one per core board building its combinations in turn (126 jobs, 311 images at
lou-21: 33 Observer and 278 core; GitHub allows 256 jobs in a matrix, `scripts/ci-plan.sh`),
then one artifact, `candidate-<revision>`, with every image, every Observer image's unsigned
manifest and its two aliases, and `SHA256SUMS`. It signs nothing and publishes nothing; the
release step on the release host does both. Every pull request and push to either branch runs
`.github/workflows/fork-pr.yml`: on `fork/observer` Heltec v3 as `arrc` and the RAK 4631 plain
repeater as `ar` and as `arrc`, on `fork/core` one ESP32 and one nRF52 board
(`scripts/ci-pr-plan.sh`), and on `fork/observer` the XIAO S3 WIO image built as a release
builds it, checked free of debug lines by `scripts/check-quiet-image.sh`.
Without any switch the image is the Observer repeater plus the fork's OTA channel.

## Tests per combination

`pio test -e native` runs every suite as an image with no feature switched on; `native_ar`,
`native_rc` and `native_arrc` run the features' suites and `test_fork_seams` with that
combination's switches on, so the
seams -- the feature token, which commands the plane admits -- are checked in the shape each
image has. `native_v2` runs `test_mqtt_v3` alone; `native_kiss_modem` is as before. The glue in
`examples/simple_repeater/` is not host-tested; a target compile of each combination is its
gate.

## Settings across combinations

Each feature keeps its settings in its own file, and a build without the feature neither
reads nor writes it:

| file | owner |
|---|---|
| `/autoreply` | auto-reply |
| `/mqttcontrol` | remote command |
| `/ota` | pull OTA, in every Observer image; read from `/mqttcontrol` until it is first written |

A node flashed from one combination to another therefore keeps every setting of a feature
it loses, and finds them again when it gets the feature back. There is one exception: an
Observer node that takes the full image over the air from `ar` or `rc` finds the feature it
lacked switched off at the first start, once. Only "on" is changed; the rest of the file
stays, the command key included ([ota.md](ota.md), `src/helpers/ForkArrival.h`).

### A power cut during a save

From lou-23 every settings file a feature owns (`/mqttcontrol`, `/autoreply`, `/ota`, `/filter`,
`/upkeep`, `/autoscope`, `/mccobs`) is saved in stages (`src/helpers/StagedFile.h`). Before, a save
rewrote the file in place, and on nRF52 the old file was removed before the new one was opened:
a power cut between the two left no file, and `/mqttcontrol` without its command key is a node
its owner can no longer reach.

A save now goes like this:

1. Write the new copy to `<file>.tmp`, followed by 8 bytes: a CRC-32, the length and a marker.
2. Read the copy back and check it.
3. Rename the old file to `<file>.bak`.
4. Rename `.tmp` to the file.
5. Remove `.bak`.

At boot, the node takes the first whole copy of the file, `.tmp` or `.bak`, in that order, and
puts it back under the file's name. A copy that fails its check is never used, so the node gets
the old settings or the new ones, never a mix of the two.

- **Settings from `.bak`:** these are one save older than the last. The command counter then
  moves forward by 50, so a command that the lost save had accepted cannot be accepted again.
  mccontrol's counters are seconds, so the owner notices nothing. `get cmd` ends with
  `settings from the backup (counter +50)`.
- **No whole copy at all:** `get cmd` ends with `settings lost (no whole copy)`, so the owner knows
  why remote control is off.
- **A file written by lou-22 or older** has no length and no CRC. The node reads it as it is,
  once, and writes it in the new form at the next save.
- **After a downgrade or a rollback to lou-22:** the settings still start at byte 0, and the 8
  bytes at the end come after every field lou-22 knows, so it reads the file as before. The one
  exception is `/autoscope`: lou-22 checks that file's exact length, refuses it, and the repeater
  then declares no region until it is set again.

Three files stay as they were: `/advstamp`, where losing it costs one early advert;
`/txbudget` and the OTA arrival marker, which are written just before a planned restart and read
once.

## Where the features attach

All feature code lives in files of its own; the repeater's `MyMesh` holds one `Fork` object
(`examples/simple_repeater/Fork.{h,cpp}`) and calls it from a few lines:

| hook | where in `MyMesh` | what the features do there |
|---|---|---|
| H1, H2 | `MyMesh.h`: `#include "Fork.h"`, `friend class Fork; Fork fork { *this };` | the object, with access to the mesh's own state |
| H3 | `MyMesh.h`: `searchChannelsByHash` and `onGroupDataRecv` forward to `fork` | auto-reply's channels and its answer to a test; without it, Mesh's defaults (no channel) |
| H4 | `begin()`, after the ACL is loaded: `fork.begin(_fs)` | each feature reads its settings file |
| H4a | `begin()`, right after the prefs load (Observer only): `fork.otaUpdateModeBoot()` | OTA update mode: on the boot an `ota update` asked for, the network link and the download only, then a restart ([ota.md](ota.md)) |
| H5 | `loop()`, after the radio: `fork.loop()` | the command queue, the ping, the automatic OTA check, the proof that marks a new image good |
| H6 | `handleCommand()`, after upstream's verbs: `else if (!fork.handleCommand(...))` | the features' CLI, before the common CLI |
| H7 | `begin()`, before `bridge->begin()`: `fork.attachBridge(bridge)` | with remote command: the control topics and the per-slot client ids |
| H8 | `onAnonDataRecv()`, first line of the anonymous-request branch: `if (fork.onAnonRequest(...)) return;` | the private test request (sub-type `0xF0`), answered on auto-reply's own path and slot |
| H9a (reserved) | `onControlDataRecv()`, first line: `if (fork.onControlData(packet)) return;` | auto-scope's request and reply (`as`); not written until auto-scope has code |
| H9b (reserved) | `createSelfAdvert()`, beside the advert data: `fork.decorateAdvert(...)` | auto-scope's fingerprint in `ADV_FEAT2`; not written until auto-scope has code |

H9 is reserved, not added: a hook line that calls nothing would be dead code in every image.
When auto-scope's repeater half is written (its plan, `meshcore-auto-scope/AUTO-SCOPE.md`,
A-03), the two lines go in on both branches with `Fork::onControlData` and
`Fork::decorateAdvert` -- inline no-ops without `WITH_AUTO_SCOPE`, as the channel hooks are
without auto-reply -- and its code in `AutoScopeHooks.cpp`; its declaration in its own
`/autoscope` file, read in `Fork::begin`, and `region client-default` through
`Fork::handleCommand`, ahead of the common CLI's `region` parser (TODO 22a rulings 1, 19).

## Two bases, one copy of the feature code

The Observer images build from `fork/observer` (the Observer's `observer-firmware` plus the
fork) and the core images from `fork/core` (upstream's release tag `repeater-v1.18.0` plus the
fork). Every file the fork owns -- listed in `scripts/fork-files.txt` -- is identical on both;
only the hook lines in each base's own files differ. Develop on `fork/observer`, then
`git checkout fork/core && scripts/fork-sync.sh fork/observer`, commit, and
`scripts/fork-check.sh` (also run by `.github/workflows/fork-files.yml` on every push) says
whether the two agree. On core OTA compiles to nothing, the command plane builds mesh only,
and their suites are ignored there and run on fork/observer. The four Observer headers the
plane's rules need are listed as fork files, so core has the same copies.

### Auto-reply on core

A core image has no MQTT and so no `mqtt.iata`: no legacy `#test-<iata>` channel, and the node
answers on `#test-<region home>` (or `autoreply.region`) and stays silent until one is set; `get autoreply` shows `legacy on, inert: no MQTT`. From lou-22 an Observer image's reply on the legacy channel also names the region's channel, once in 24 hours per sender (`set autoreply.hint on|off`, default on; [autoreply.md](autoreply.md)).
Its replies are measured by the Observer nodes that hear them. Cost, measured on `fork/core`
(static RAM / flash, `ar` against the same board with no feature):

| board | RAM | flash |
|---|---|---|
| RAK_4631_repeater (nRF52840) | 33 784 → 34 576 (+792 B) | 469 620 → 484 612 (+14 992 B of 815 104) |
| Heltec_t114_repeater (nRF52840) | 31 904 → 32 696 (+792 B) | 427 604 → 442 596 (+14 992 B) |

## The index a web page reads

Every release carries `firmware-index.json` (TODO 22a ruling 25): one row per image file --
board, base, features, MCU, version, file, URL, SHA-256, the form (`bin`, `merged`, `uf2`,
`zip`) and how to flash it, and for Observer images the manifest it asks for -- and `sig`, the
release key's Ed25519 signature over the rest as canonical JSON (keys sorted, no spaces,
ASCII). A page reads that one file and never parses an image name;
`scripts/manifest.py verify-index` checks it. `release-candidate.sh` writes it.
