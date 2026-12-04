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

Measured 2026-12-04, Bluetooth companion image per board. *Stock* is MeshCore 1.19.0 as merged
(commit 9c0f9b8b, built unchanged); *lou* is this branch at 0bb012f8 built as
`scripts/build-matrix.sh -k companion` builds it (`-DLOU_COMPANION=1 -DENABLE_USB_INTERFACE=1`,
the Heltec V4 on lou's own ESP32 core). Bytes.

| board | flash stock | flash lou | more | of the flash | RAM stock | RAM lou | more |
|---|---|---|---|---|---|---|---|
| Heltec V4 (ESP32-S3) | 1 713 713 | 1 744 709 | +30 996 | 26.6 % | 197 048 | 199 336 | +2 288 |
| RAK 4631 (nRF52840) | 520 896 | 534 960 | +14 064 | 75.1 % | 150 280 | 152 368 | +2 088 |
| Seeed T1000-E (nRF52840) | 347 660 | 367 212 | +19 552 | 51.8 % | 145 940 | 148 020 | +2 080 |
| LilyGo T-Echo Card (nRF52840) | 389 368 | 408 312 | +18 944 | 57.3 % | 147 672 | 149 752 | +2 080 |

The T1000-E and the T-Echo Card grow more than the RAK 4631 because the USB connection comes into
their Bluetooth image; the RAK's stock image has more of it already. RAM is the image's static
memory, of which about 0.7 KB is the four messages the radio may be trying again. The RAK 4631 is
the tightest of the four at 75 % of its flash; no board of the 93 has been found that does not
fit, and not all 93 have been built at this commit.

## What has not been run

Everything on this page is pinned by host tests (963 at this commit) and compiles for the boards
above. None of it has run on a radio yet: no current has been measured, no message has been
received in light sleep, no alarm has gone out, no buzzer has stayed silent. The bench is next,
and its results go in [companion-power.md](companion-power.md) and here.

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
