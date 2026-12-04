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
