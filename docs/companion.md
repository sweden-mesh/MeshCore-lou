# The lou companion (lou-22)

A lou companion is MeshCore's companion firmware with additions. It speaks the stock companion
protocol, so every app works with it; the additions are reached with console commands
([companion-lou.md](companion-lou.md), for app writers). One image per board serves Bluetooth and
USB, and Wi-Fi on the boards where MeshCore puts it ([fork.md](fork.md)).

| addition | what it does | reference |
|---|---|---|
| auto region | learns the region the repeaters nearby declare, also on the move | [auto-scope-guide.md](auto-scope-guide.md) |
| power saving | eight switches and the profiles off, recommended, extreme | [companion-power.md](companion-power.md) |
| low battery | powers itself off before the cell is drained flat | [companion-power.md](companion-power.md) |
| waiting messages | kept across a dropped link and a power-off | [companion-lou.md](companion-lou.md) |
| an alarm on `#sos` | `!SOS` with position and battery, in FieldMesh's format, and an all-clear | [companion-lou.md](companion-lou.md) |
| resends | the radio tries a private message again by itself, 0 to 5 times, off until an app switches it on | [companion-lou.md](companion-lou.md) |
| quieter notifications | the buzzer silent while an app is connected, and in quiet hours | [companion-lou.md](companion-lou.md) |
| position privacy | the shared position rounded to a square of 100 m, 500 m or 1 km | [companion-lou.md](companion-lou.md) |
| blocked senders | chat messages from up to 8 senders are thrown away | [companion-lou.md](companion-lou.md) |
| two copies | the key and the settings each have a second copy | below |

## What a radio does before anyone touches it

"We are an addition": a lou companion flashed over a stock one behaves like the stock one except
for the rows marked *on*.

| addition | from the start | switched with |
|---|---|---|
| auto region | *on*, unless the owner has set a default region | the app's default-region setting |
| power saving | off; *recommended* on a chip family once its bench has passed | `power off\|recommended\|extreme`, `set power.<switch>` |
| low-battery power-off | *on* at 3.30 V, with a warning from 3.50 V | `set lowbatt <mV>\|off` |
| waiting messages kept | *on* | nothing |
| two copies of key and settings | *on* | nothing |
| Bluetooth and USB in one image | *on*; Wi-Fi off until an SSID is set | `set wifi.ssid`, `set wifi.pwd` |
| blocked senders | none | `block key\|name\|del\|clear` |
| position rounding | off (exact) | `set pos.round off\|100\|500\|1000` |
| an alarm on `#sos` | sent only on the command | `sos`, `sos <lat>,<lon>`, `sos clear` |
| quieter notifications | off | `set quiet.app`, `set quiet.hours` |
| resends by the radio | off (0) | `set resend 0..5` |

`lou` answers with one line that says which of these an image has (`has=`) and how they stand.

## What it costs in flash and memory

Measured 2026-12-04, Bluetooth companion image per board, both built as a release image is: the
board's debug output off and the ESP32 core's own log off. *Stock* is MeshCore 1.19.0 as merged
(commit 9c0f9b8b); *lou* is this branch at a73755f7 with `-DLOU_COMPANION=1
-DENABLE_USB_INTERFACE=1`, the Heltec V4 on lou's own ESP32 core. Bytes.

| board | flash stock | flash lou | more | of the flash | RAM stock | RAM lou | more |
|---|---|---|---|---|---|---|---|
| Heltec V4 (ESP32-S3) | 1 673 321 | 1 704 229 | +30 908 | 26.0 % | 196 984 | 199 272 | +2 288 |
| RAK 4631 (nRF52840) | 518 608 | 532 688 | +14 080 | 74.7 % | 150 280 | 152 368 | +2 088 |
| Seeed T1000-E (nRF52840) | 347 660 | 367 244 | +19 584 | 51.8 % | 145 940 | 148 020 | +2 080 |
| LilyGo T-Echo Card (nRF52840) | 389 368 | 408 328 | +18 960 | 57.3 % | 147 672 | 149 752 | +2 080 |

Why the T1000-E and the T-Echo Card grow about 5 KB more than the RAK 4631 has not been looked
into. RAM is the image's static memory, of which about 0.7 KB is the four messages the radio may
be trying again. The RAK 4631 is the tightest of the four at 75 % of its flash. All 93 were built on
2026-12-05: 90 fit, three do not. The LilyGo T-Lora V2.1-1.6 is 3 605 bytes over its 1 920 KB
slot; the Station G2 and Station G3 are 27 037 and 28 937 bytes over their 1 280 KB slot (stock
MeshCore 1.19 leaves them about 4 KB). The operator decided on 2026-12-05 that they get no lou companion image: they run
stock MeshCore, and the build list leaves them out.

## What has been run, and what has not

Everything on this page is pinned by host tests (963 on this branch) and compiles for the boards
above. On a radio, so far (2026-12-04, one Heltec V4): the image flashed over an earlier
companion kept its key and its 21 contacts; `lou`, the power profiles and single switches, the
low-battery voltage, position rounding, quiet times, the block list and the resend setting
answer as documented, refuse what they should, and survive a restart; the USB port carries
frames only.

Not yet on any radio: no current has been measured, no message has been received in light
sleep, no alarm has gone out, no buzzer has stayed silent, nothing has run on an nRF52, an
ESP32-C3 or a classic ESP32. Results go in [companion-power.md](companion-power.md) and here.

## Two copies of the key and the settings

A companion's key is who it is to everyone it has talked to: a radio that loses it comes back as a
stranger. So the key file has a second copy (`_bak` beside `_main` in the identity store), and the
settings file too (`/prefs.bak` beside `/prefs.json`). At every start:

- a first copy that reads well is the truth, and the second is made to match it, once and only
  when it differs;
- a first copy that is missing or damaged (a settings file cut off in the middle of a save, a key
  file of erased flash) is replaced from a second copy that reads well;
- with both bad the radio does what MeshCore does: a new key, default settings.

A save writes the first copy only, so a save that a power-off cuts short can damage one copy,
never both. The second copy of the settings is therefore as old as the last start. A key is never
thrown away for a doubt: a first copy whose public half does not fit its private half is still
used, unless the second copy's halves do fit. A key the owner imports is written to both copies.
The rule is `src/helpers/TwoCopies.h`.
