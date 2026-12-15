# Upkeep

> In every image of this fork, from lou-21 ([fork.md](fork.md)). The radio watchdog is in the
> images without Wi-Fi only: the Observer images have the Observer's own, `radio.watchdog`.
> Three core `arrc` images have no upkeep, for want of flash: RAK 3x72, Tiny Relay and Wio-E5
> (`NO_FORK_UPKEEP`, `scripts/build-matrix.sh`); their `ar` and `rc` images have it.

Four rules that keep a repeater on the mesh without a visit. Each is a setting, kept in the
file `/upkeep`, and each can be changed over the command plane ([mqtt-control.md](mqtt-control.md)).
None of them sends anything.

| setting | default | what it does |
|---|---|---|
| `cutoff` | on, 3400 / 3700 mV | stops forwarding on a low battery, resumes when it has charged |
| `watchdog` | 30 min | resets a radio that has heard nothing for too long (images without Wi-Fi) |
| `advert.spread` | 60 min | sends the node's own flood advert up to this much after it is due, at random |
| `advert.limit` | off | forwards at most this many flood adverts per sender in 12 hours |

## The battery cut-off

Below `cutoff.stop` the node forwards nothing of others'. It keeps listening, answers its owner,
and sends its own adverts, announces and replies. Above `cutoff.resume` it forwards again. The
battery is read once a minute, the reading `announce.*` and the status use, and three readings in
a row past a threshold decide, so a dip under a transmit does not stop a node.

```
get cutoff                 > on, stop 3400 mV, resume 3700 mV, battery 3912 mV
set cutoff on|off
set cutoff.stop <mV>       1000-20000, below cutoff.resume
set cutoff.resume <mV>
```

The default suits Li-ion. A LiFePO4 battery rests near 3.3 V and is full at about 3.6 V, so it
would stop early and almost never resume: set your own, for example `set cutoff.stop 2900` and
`set cutoff.resume 3300`. A board that cannot read its battery reads 0, and the rule never applies
there. A board that reads its battery wrongly (a divider that is not fitted) may stop forwarding
for good: `get cutoff` shows the reading, and `set cutoff off` switches it off.

## The radio watchdog

A radio can hang in receive and hear nothing until it is reset. The watchdog counts what the radio
receives, good packets and bad, and learns how quiet the node's mesh gets: the limit is three
times the longest quiet stretch of the last day or this one, at least `watchdog` minutes and at
most a day, so a quiet night does not trip it. Past the limit the radio is reset, once. Still
silent after twice the limit, the node restarts, but only once it has a full day of evidence: at
most one restart a day, and never on the day it booted.

```
get watchdog               > 30 min at least, limit now 90 min, nothing heard for 2 min, 0 radio resets
set watchdog <0-1440>      minutes at least; 0 = off
```

## Spreading the flood advert

A site whose power comes back brings every node up at once, and each sends its flood advert at the
same moment one interval later (`flood.advert.interval`, 47 hours by default). With
`advert.spread`, each time the node schedules its flood advert it adds a random delay below the
spread, at most a quarter of the interval. The node's adverts are no more frequent than before.

```
get advert.spread          > 60
set advert.spread <0-720>  minutes; 0 = upstream's exact interval
```

## The advert limit

A repeater forwards every flood advert it has not seen before, so a node that adverts every few
minutes costs every repeater in range airtime. With `advert.limit` the node forwards at most that
many flood adverts of one sender in 12 hours and drops the rest. It remembers the last 16 senders;
the one whose period began first gives way to a new one. Off by default.

```
get advert.limit           > 2 per sender in 12 h, 5 dropped
set advert.limit <0-255>   0 = off
```

Upstream's `flood.max.advert` is a different rule: it limits how many hops an advert travels, not
how often a sender's adverts are forwarded.

## The advert's timestamp

A companion that knows a node drops its advert as a replay unless the advert's timestamp is above
the last one it stored. After a power cut the node's clock starts over (an nRF52 or STM32 at
15 May 2024, an ESP32 at 1 March 2026), so until someone set the clock every companion that knew
the node stopped updating it. Now the node keeps the newest timestamp it has sent on flash,
written at most once an hour, and while its clock was never set it sends one an hour past that;
and it never sends a timestamp at or below the one before it since boot. A node whose clock is set
sends its clock. No setting: it only ever changes what an advert would otherwise carry.

## The owner's mesh clock

A node without a time server has no clock after a power cut. From lou-21 it takes the time from
the adverts of its owner's other nodes, and from nobody else (operator 2026-11-30). A node whose
clock is set, with the command plane and a command key, puts a two-byte tag in its adverts: the
first two bytes of SHA-256(`mcc3/clock|`, the command key, its own key, the advert's timestamp),
in the advert's Feat1 field, which every MeshCore parser reads and skips. Only a node with the same
command key can make or check it. A node that hears such an advert takes its time while its own
clock was never set (before 2026-11-01: an nRF52's 2024, an ESP32's 1 March 2026), and once it is
set, only forward and only by more than two minutes; a clock that is ahead comes back by the
owner's signed `time`. An Observer image takes it only until its time server has answered. A node
whose name and position fill the advert has no room for the tag and offers none. No new packets:
the tag rides the adverts the node sends anyway. Images without the command plane have no command
key and neither offer nor take; nor does the Wio-E5 mini's `rc` image, for want of flash
(`NO_FORK_MESH_CLOCK`).

```
get clock.mesh             > on, 2 times, last from 1A2B3C4D
set clock.mesh on|off      both offering and taking
```

## A clock that cannot be the present (lou-22)

A clock that runs ahead is worse than one that was never set. MeshCore moves a clock forward
only, from the console, from an app and from the mesh, so nothing could bring it back; and every
radio that hears an advert stamped in the future ignores that sender's later adverts. On
2026-12-04 a Heltec V4 companion read 2072 after a new image was flashed, and its 21 contacts
were stamped decades ahead. From lou-22 a time counts only when it can be the present: not after
1 January 2050, and not more than ten years after the image's own build day.

- **The ESP32's clock across a reset.** An ESP32 keeps its time in RTC memory over a soft reset,
  with a check word. It uses that time only between 1 March 2026 and 1 January 2050, and only
  with the check word, which lou-22 writes beside it. A time with no check word (left by the
  image before) is used only within 30 days before and 400 days after the image's build day.
  Anything else starts the clock as never set. Stock MeshCore 1.19 checks the lower bound only.
- **A companion's contacts.** MeshCore sets a companion's clock at every start from its newest
  contact stamp. A stamp that cannot be a time is no longer followed. Such a stamp is read as
  1 March 2026, the firmware's earliest time, so the contact is still listed to the app (a stamp
  of 0 hid it), and the file is mended when the contacts are next saved. The clock is set from a
  contact stamp only when the stamp is later than that earliest time and can be a time.
- **The app can set the clock back.** `CMD_SET_DEVICE_TIME` takes an earlier time when the
  companion's present clock cannot be the present. Stock refuses, which leaves such a radio out
  of reach of its own app.
- **The owner's mesh clock.** A repeater does not take a time from its owner's adverts (above)
  that cannot be the present, so one owner node with a clock ahead cannot carry the owner's
  other repeaters with it.

A clock that is ahead but still plausible (a few hours or days) is not caught by these rules. On a
repeater with the command plane, the owner's signed `time <epoch>` sets it either way (see
[mqtt-control.md](mqtt-control.md), "Mending a clock remotely").

## Retransmit suppression and contention

Two rules for the floods a repeater passes on, both off by default and every threshold a setting
(operator 2026-11-30: built now, the values to come from measurement on more than one mesh).

- `retx.dups N`: a flood this node holds to retransmit (upstream's random delay) is dropped once
  it has heard N other copies of it, since its neighbours have carried it already. 0 is off.
- `retx.stretch S`: the flood retransmit delay is stretched by S tenths times the share of the
  channel that was busy with what this node heard over the last `retx.window` seconds (the last
  full window and the part of this one), so a crowded channel spreads the retransmits further.
  `retx.stretch 20` on a channel busy half the time doubles the delay. 0 is off.

```
get retx                   > dups 0, stretch 0.0, window 60 s, channel 41 per mille busy, 0 dropped
set retx.dups <0-15>
set retx.stretch <0-100>   tenths
set retx.window <10-3600>  seconds, 60 by default
```

A dropped retransmit is airtime saved, and a flood that only this node would have carried further
is lost: whether either rule helps is a matter for the before-and-after nights. The Wio-E5 mini's
`rc` image has neither, for want of flash (`NO_FORK_RETX`).

## The loop task's stack

```
get stack                  > loop: 2864 of 4096 B used at most, 1232 B never touched (69 %)
```

The most stack the loop task has used since boot, out of its size: 4096 bytes on an nRF52, 8192 on
most ESP32 boards. Read-only, and allowed over the command plane. The build checks the deepest call
chains it can see (`scripts/check_stack_chain.py`), but calls through pointers and precompiled code
are not in that figure; this is the real one. A board without a loop task (RP2040, STM32) answers
with an error.
