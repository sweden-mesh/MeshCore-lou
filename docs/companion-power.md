# Power saving in a lou companion (lou-22)

A lou companion has one switch per power-saving feature and three profiles that set them. This page
is the reference for the console commands; an app sends them over the companion protocol's console
frame (`CMD_RUN_CLI_COMMAND`, protocol 14 and later).

**State of the work:** the settings, the profiles and the commands are in, and the ESP32 switches
every switch does its work on ESP32 boards. On nRF52 boards `idle` changes nothing yet (the chip
already sleeps by itself; its slower advertising is still to do).

## Commands

| command | answer |
|---|---|
| `power` | `profile=<off\|recommended\|extreme\|custom> <switch>=<0\|1> ... rx=<off\|on\|deep>` |
| `power off` \| `power recommended` \| `power extreme` | sets the profile's switches, answers as `power` |
| `set power.<switch> on\|off` | one switch, answers as `power` |
| `set power.rx off\|on\|deep` | radio RX sleep: off, the level that hears every sender, the deep level |

A set that matches no profile reads as `custom`. A board is shown only the switches its chip has.

## Switches

| switch | what | boards |
|---|---|---|
| `cpu` | the processor runs between 10 and 80 MHz as load demands | ESP32 |
| `ble.sleep` | the Bluetooth radio sleeps between its connection events | ESP32 |
| `ble.tune` | a slow Bluetooth link while idle, a fast one while the app syncs | ESP32 |
| `light` | the chip sleeps between events; held off while a PC is on the USB port | ESP32 |
| `idle` | sleep while no phone is connected | all |
| `gps` | the GPS is powered for a fix, then off | all |
| `lna.off` | the external receive amplifier off (shorter range) | all |
| `rx` | the LoRa radio sleeps between listening windows: `on` assumes a 16-symbol preamble and hears every sender; `deep` assumes 32 symbols and does not hear senders older than MeshCore 1.16 | all |

## Profiles

| profile | ESP32 | nRF52 |
|---|---|---|
| `off` | nothing | nothing (the chip's own idle sleep is MeshCore's and stays) |
| `recommended` | `cpu`, `ble.sleep`, `ble.tune`, `light` | `rx=on` |
| `extreme` | recommended, and `idle`, `gps`, `lna.off`, `rx=deep` | recommended, and `idle`, `gps`, `lna.off`, `rx=deep` |

## What a radio starts in

While its owner has chosen nothing, a radio is in `recommended` if its chip family has passed the
bench, and `off` otherwise. No family has passed yet (`POWER_BENCHED_ESP32`, `POWER_BENCHED_NRF52`
are 0), so today every radio starts `off`. The first `power ...` or `set power...` is the owner's
choice from then on, also when a later release changes the starting state.

## What is in force

The switches say what the owner wants; three things hold them back:

- **Wi-Fi on:** nothing is in force. Wi-Fi draws far more than all of this saves.
- **The companion repeats for others:** no radio RX sleep.
- **A PC on the USB port:** no light sleep and no idle sleep (light sleep cuts the USB link).

## `ble.tune`: the pace of the Bluetooth link

With the switch on, the radio asks the phone for a slow link while nothing is said (60 ms between
link events, one may be skipped) and a fast one while the app syncs (15 ms). The link starts fast
when it is secured, goes slow after 2 seconds without a frame from the app, and fast again when
the app sends 3 frames with less than 2 seconds between them. Only frames from the app count.
While no phone is connected the radio advertises every 200 ms instead of every 20 to 40. It is a
request: a phone may decline it, and then its own timing stays. Off: the link is as MeshCore
leaves it, and nothing is asked. From IoTThinks' PowerSaving 18 (the tuning by jhuebert), with
its numbers; the rule is `src/helpers/BleLinkPace.h`.

## `rx`: the radio sleeps between listening windows

The radio itself (SX1262, SX1268 and LR1110; other radios stay in continuous receive) sleeps
between short listening windows timed to catch the preamble a sender puts in front of a packet.
`on` assumes 16 symbols of preamble, which every MeshCore sender has, so nothing is missed by
design; `deep` assumes the 32 symbols that senders from MeshCore 1.16 use at SF 8 and below, sleeps
longer, and does not hear older senders. Both use the catch level PowerSaving 18 calls balanced.
At SF 8 and 62.5 kHz the radio listens about 68 % of the time with `on` and about 36 % with `deep`.
While the companion repeats for others the radio does not sleep. The code is the fork's port of
IoTThinks' RX power saving (docs/rx-power-saving.md); a companion whose `rx` was never on drives
its radio exactly as MeshCore does. The repeater's `set radio.rxps` is not the companion's way in:
the power switch is.

## `gps` and `lna.off`: MeshCore's own settings, held by the switch

`gps`: MeshCore 1.19's `gps period` is how often the GPS is powered for a fix. While the switch is
in force the period is at least 30 minutes: a GPS the owner runs continuously gets 30 minutes, a
shorter period is lengthened, a longer one is kept. The owner's own setting is not changed and is
back the moment the switch is off. Position shared in adverts is then up to half an hour old.

`lna.off`: on the boards whose receive amplifier can be switched (the Heltec V4 family, the T096,
the Station G3, the Wio Tracker L1 1W), the switch turns it off with the board's own command, which
is the same as `set radio.fem.rxgain off` and is stored. If the switch found the amplifier on, it
remembers that and turns it back on when it is no longer in force; an amplifier the owner had off
stays off. Range is shorter with the amplifier off. While the switch is in force, switching the
amplifier on by hand lasts two seconds. Other boards are asked once and left alone.

## `idle`: what is given up while nobody is connected

Idle begins when no app has been connected for 60 seconds, and ends at once when a phone connects,
a frame arrives on any connection, or a byte arrives on the serial port (which then holds it off
for 60 seconds, so a PC app's second try is answered). While idle, on an ESP32:

- Bluetooth advertises once a second, so a phone needs a moment longer to find the radio;
- a board with a USB bridge (Heltec V3) sleeps between events too, which `light` alone does not
  allow there, and a serial byte wakes it;
- the main loop rests 50 ms between turns instead of 10.

Bluetooth is never switched off and the LoRa radio is not touched: messages keep arriving and
wait in the queue. A GPS that is taking a fix holds light sleep and idle off, as a PC on the USB
port does: light sleep would lose the GPS's bytes.

## Light sleep and the radio's interrupt

MeshCore learns of a packet from an edge on the radio's IRQ line, and an ESP32 in light sleep does
not see an edge. So while `light` or `idle` may have put the chip to sleep, the main loop looks at
the line's level at the start of every turn and notes the interrupt the edge would have given
(`RadioLibWrapper::noteIrqLine`): only while one is waited for and none is noted, so nothing is
seen twice. The chip wakes by its own timer at least every 10 ms (50 ms when idle), which is how
long a packet can wait. A board with no known IRQ line (`P_LORA_DIO_1`) gets no light sleep.

## Low battery: the radio powers itself off

Beside the profiles, and on from the start: a lithium cell that is run flat loses capacity for
good. The radio reads its battery once a minute and powers off after three readings in a row under
the threshold, 3300 mV unless set otherwise. The guards: never in the first five minutes after a
start (a threshold set too high, or a board that reads its battery wrong, can always be corrected),
never on a reading of zero (a board that cannot read its battery), never on external power.

| command | answer |
|---|---|
| `get lowbatt` | `> 3300 mV (battery 3912 mV, warn from 3500 mV)`, or `> off` |
| `set lowbatt <mV>` | 2800 to 3700; a higher value would switch a healthy cell off and is refused |
| `set lowbatt off` | never powers off |

An app warns from 200 mV over the threshold. Boards whose MeshCore build already powers off at a
fixed voltage (`AUTO_SHUTDOWN_MILLIVOLTS`, 3400 mV on the Heltec V3) keep doing that, on a single
reading, as before: on those the fixed one acts first. Stored as `lou_lowbatt`; the rule is
`src/helpers/LowBattery.h`.

## ESP32: what the chip needs

`cpu`, `light` and the real gain of `ble.sleep` need power management compiled into the Arduino
core (`CONFIG_PM_ENABLE`). The stock core has it off: the firmware asks, is refused, and leaves
the processor alone (`CompanionPowerEsp32::supported()` is false). lou's ESP32 companion images
are built with a core of our own that has it on (`scripts/esp32-core/`: the S3, C3 and classic ESP32 on
Arduino-ESP32 2.0.17; the C6, which needs Arduino-ESP32 3.x, on its own build, `build-core-c6.sh`). With it, the processor runs between 10
and 80 MHz, and automatic light sleep is used only on boards whose USB port is the chip's own
(Heltec V4, Xiao S3 and C3); on a board with a USB bridge (Heltec V3) `light` changes nothing.
While `cpu` or `light` is in force the main loop rests 10 ms whenever the mesh and the app link
have nothing waiting, which is what lets the chip slow down.

Stored as one number, `lou_pwr`, in the companion object of the settings file. The rules are in
`src/helpers/CompanionPower.h` and pinned by `test/test_companion_power`.
