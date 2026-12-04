# Power saving in a lou companion (lou-22)

A lou companion has one switch per power-saving feature and three profiles that set them. This page
is the reference for the console commands; an app sends them over the companion protocol's console
frame (`CMD_RUN_CLI_COMMAND`, protocol 14 and later).

**State of the work:** the settings, the profiles and the commands are in. The features themselves
are added one by one after this; until then a switch is stored and shown and changes nothing.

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

Stored as one number, `lou_pwr`, in the companion object of the settings file. The rules are in
`src/helpers/CompanionPower.h` and pinned by `test/test_companion_power`.
