# A lou companion, for app writers

A lou companion (lou-22 and later) is a MeshCore companion with additions. It speaks the stock
companion protocol unchanged: an app that knows nothing of lou works as with any companion. What
lou adds is reached with **console commands sent over the protocol's console frame**
(`CMD_RUN_CLI_COMMAND`, code 66, protocol version 14 and later; the answer is
`RESP_CODE_CLI_REPLY`, code 29, as text). No frame was added and none was changed.

## Is this a lou companion?

Send `lou`. A lou companion answers one line of `key=value` words separated by spaces:

    lou=1 chip=esp32 has=power,lowbatt,region,usb,wifi power=recommended pm=1 held=- region=learning lowbatt=3300

Any other companion answers `Unknown command`. (The firmware's version is the stock `ver`.)

| key | values | meaning |
|---|---|---|
| `lou` | `1` | the format of this line. A later format only adds keys and `has` words: ignore what you do not know |
| `chip` | `esp32`, `nrf52`, `other` | the processor family; it decides which power switches exist |
| `has` | words joined by commas | what this image has. Show a control only for a word you find |
| `power` | `off`, `recommended`, `extreme`, `custom` | the power profile; `custom` when the switches match none |
| `pm` | `0`, `1` | ESP32 only: `0` means the build cannot scale the processor or sleep it, so `cpu` and `light` change nothing |
| `held` | `-`, or reasons joined by `+` | why not everything that is switched on is in force now: `wifi` (Wi-Fi is on: nothing is in force), `usb` (a PC on USB: no sleep), `gps` (the GPS is taking a fix: no sleep), `repeat` (the radio repeats for others: no radio RX sleep) |
| `region` | `learning`, `learned`, `pinned`, `off` | how the default region is chosen (`learned`: learning, and a region heard is held); the region itself is in the protocol's default-scope frame |
| `lowbatt` | millivolts, `0` | the voltage under which the radio powers itself off; `0` when that is off |

## The `has` words

| word | commands | reference |
|---|---|---|
| `power` | `power`, `power off\|recommended\|extreme`, `set power.<switch> on\|off`, `set power.rx off\|on\|deep` | [companion-power.md](companion-power.md) |
| `lowbatt` | `get lowbatt`, `set lowbatt <mV>\|off` | [companion-power.md](companion-power.md) |
| `sos` | `sos`, `sos <lat>,<lon>`, `sos clear` | below |
| `resend` | `get resend`, `set resend 0..5` | below |
| `waitsave` | `get waiting.save`, `set waiting.save off\|1..60` | below |
| `bootquick` | `get boot.quick`, `set boot.quick on\|off` | below |
| `regionsave` | `get region.save`, `set region.save on\|off` | below |
| `quiet` | `get quiet`, `set quiet.app on\|off`, `set quiet.hours off\|HH:MM-HH:MM` | below |
| `privacy` | `get pos.round`, `set pos.round off\|100\|500\|1000` | below |
| `block` | `block`, `block key <hex>`, `block name <name>`, `block del <n>`, `block clear` | below |
| `region` | none: the stock default-scope frames (`CMD_SET_DEFAULT_FLOOD_SCOPE` with the name `<auto>` to learn, a name to pin, empty to switch off) | [auto-scope-guide.md](auto-scope-guide.md) |
| `usb` | none: the image also serves the app over USB serial; the connection that last connected or last sent a frame is the one answered | [fork.md](fork.md) |
| `wifi` | the stock `set wifi.ssid`, `set wifi.pwd`, `set wifi.enabled` | MeshCore's `companion_cli.md` |

Later releases add words. An app written for lou-22 shows nothing for a word it does not know.

## How to use it

1. After the stock start-up, send `lou` once. No answer line starting with `lou=`: stop here.
2. Build the settings page from `has`.
3. For power saving send `power` and show its answer: the profile, and one switch per word it
   lists (a board is shown only the switches its chip has).
4. After each `set` the radio answers the new state: show that, not what was asked for.
5. Show `held` when it is not `-`: it is the answer to "I switched it on and nothing happened".
6. Warn about the battery from 200 mV over `lowbatt` (the radio says the voltage in `get lowbatt`
   and in the stock battery frame).

## The radio tries a private message again

MeshCore leaves trying again to the app, so a message is only tried again while the phone is
connected and awake. `set resend 2` (0 to 5, 0 is off and the default) makes the radio do it: when
the wait MeshCore estimates for an attempt passes with no confirmation, it sends the same message
again, up to that many extra times, the last one by flood after resetting the path, as the stock
app does. **An app that sets this must stop its own retries**: both layers trying again would
multiply the transmissions. The radio keeps its side of that: a message the app sends with an
attempt number other than 0 is the app's own retry and is sent once.

What the app sees for a message it sent as attempt 0:

1. The stock answer to the send, with the confirmation code and the first wait, as always.
2. For every extra attempt a frame `C8 01 <code, 4> <attempt> <wait ms, 4>`: sent again; the code
   is always the one from step 1, the wait is the new estimate.
3. At the end one of: the stock confirmation frame (`82`) with the code from step 1, whichever
   attempt was confirmed; or `C8 02 <code, 4> <attempt> 00000000`: every attempt went unconfirmed
   (or the contact is gone, or the message could not be sent again).

`C8 03 <code, 4> 00 00000000` right after step 1 means the message was sent once and is not tried
again: four are tried again at a time and this was a fifth; the app may retry that one itself.
The frames go to a connected app only; after a dropped link an app should treat a message still
without an end as unknown. The first wait in step 1 is for the first attempt only, so an app must
not mark the message failed when it passes. Texts longer than 158 bytes get at most 3 extra
attempts (a MeshCore limit on attempts above 3). Settings and waiting messages do not survive a
restart of the radio.

## Quieter notifications

For radios with a buzzer or a vibration motor; the word is in `has` on every lou companion, and
on a radio with neither the settings do nothing.

| command | does |
|---|---|
| `get quiet` | `> app=on hours=22:00-07:00` |
| `set quiet.app on\|off` | silent while an app is connected: the phone already makes the sound |
| `set quiet.hours 22:00-07:00\|off` | silent between two times of the local day, also across midnight |

Both are off until switched on. Local time is the radio's clock plus its time zone setting
(`set tz.offset <hours>`, answered `OK`), so an app that sets quiet hours should set the time zone too; on a radio whose clock
was never set there are no quiet hours. Only the sound is held back: the message is kept and
shown as always. The stock mute is untouched and wins: a muted buzzer is silent whatever these say.

## An alarm on `#sos`

| command | sends on the hashtag channel `#sos` | answer |
|---|---|---|
| `sos` | `!SOS 48.7758,9.1829 bat78%` with the radio's own GPS fix, `!SOS no GPS bat78%` without one | `> sent: !SOS ...` |
| `sos <lat>,<lon>` | the same with the position the app hands over (the phone's) | `> sent: !SOS ...` |
| `sos clear` | `!ALLCLEAR bat78%` | `> sent: !ALLCLEAR ...` |

The text is FieldMesh's, so a FieldMesh radio that has the channel sounds its alarm, and theirs can
be read here. The all-clear is lou's own; it does not contain `!SOS`, which FieldMesh takes for an
alarm wherever it stands in a text. The position is the exact one whatever `pos.round` says, and
never a guess: without a fix the radio holds now, and without one from the app, the alarm says
`no GPS`. An app with a phone's position should always hand it over.

Each command is one transmission of about half a second, flooded like any group message. A second
alarm within a minute is refused (`Error, sent less than a minute ago, wait 42 s`); the all-clear
has its own minute. The radio needs no channel set up to send. To **hear** alarms an app adds the
hashtag channel `#sos` like any other and should notify on a text that contains `!SOS` there, and
only there. An app must put the command behind a deliberate act (a hold, a confirmation): the
radio sends at once.

An alarm that went out as `no GPS` on a radio that has a GPS switches the GPS on and, if a fix comes
within 10 minutes, sends once more with the position (lou-22, as FieldMesh does): one more
transmission at most. An all-clear or an alarm with a position ends that wait, and a GPS the alarm
switched on goes off again.

A radio with a buzzer, a vibration motor or a screen sounds an alarm it hears on `#sos` itself
(lou-22): at once, again every 15 s, until a button is pressed; the first press only acknowledges.
Quiet hours and a connected app do not silence it; the owner's buzzer switch does (the screen and
the vibration remain). An all-clear heard on `#sos` ends it. The channel must be in the radio's
channel list, as for any channel it hears.

## Position privacy

MeshCore's own two settings stay as they are and are set with the stock frames: whether adverts
carry the position at all, and who may ask for it in telemetry (nobody, the contacts allowed one
by one, everyone). `set pos.round` adds the middle: the position is moved to the centre of a
square of 100, 500 or 1000 metres, always the same centre for the same square, so many adverts
do not average back to the true place. Rounded:

- the position in every advert the radio makes, also the card it exports of itself;
- the position in telemetry when everyone may ask for it.

Exact, whatever the rounding: telemetry to a contact the owner allowed by name, and what the app
itself reads from the radio. Altitude is not rounded. An app that shows "where I am seen" should
show the square, not the point.

## Blocked senders

Up to 8 senders whose chat messages the radio throws away before they reach the queue.

| command | answer |
|---|---|
| `block` | `> 2 of 8; 0 key 0a1b2c3d4e5f; 1 name Somebody` |
| `block key <hex>` | blocks private messages from the contact whose public key starts with these bytes (12 to 64 hex digits; the 6-byte prefix a message frame carries is enough) |
| `block name <name>` | blocks group messages written under exactly this name |
| `block show <n>` | `> 1 name Somebody`: one entry whole. The list's own line holds what fits in about 140 characters; with long names ask for each of the `2 of 8` |
| `block del <n>` | removes entry `n` as `block` numbers them |
| `block clear` | removes all |

A private message is known by its sender's key. A group message carries no key, only the name in
front of its text, so a group sender is blocked by name: it can be dodged by changing the name,
and it stops the ordinary nuisance, not a determined one. To block a person everywhere an app adds
both. Only chat text is thrown away: a blocked repeater still answers a login, and adverts are
untouched. The sender is not told.

## Messages that wait for the app

Unchanged for an app: ask for the next message until the radio says there is none. What changed
is when a message leaves the radio's queue: not when it is handed out, but when the app asks for
the next one (or gets "no more"). So an app must keep asking until "no more", as the stock app
does; one that stops early is handed the last message again at its next start. After a link that
dropped in the middle, the message that was on its way is handed out again, so an app may see a
message twice and should drop the copy (same sender, same sender time, same text). Messages
waiting at a power-off (low battery, the `poweroff` command, the screen's menu) are saved, up to
16 KB of the newest, and are there again after the next start. A crash, a pulled battery or a flat
cell gives no warning, and loses them, although their senders were told they arrived. `set
waiting.save <minutes>` (1 to 60; `off`, the default) also writes them at most once in that many
minutes when the list changed, so such a loss is limited to what came in during the last wait;
after a start the saved file is kept as the fallback until the next write, so the app may see a
message it already took once more. `get waiting.save` shows the setting and how many wait.

## Quick start-up

`set boot.quick on|off` (on by default; saved; from the next start) gathers what makes the radio
answer its app sooner after a start. Today that is one thing: the GPS is looked for in the loop
instead of during setup, so a radio with no GPS fitted answers at once rather than after stock's
5 s wait, and one with a GPS finds it as soon as it speaks. Off, the radio starts as stock 1.19.
`get boot.quick` shows it. Keeping the waiting-message and blocked-list files instead of looking
for absent ones takes about 1.7 s more off every start, with no setting.

## A learned region on flash

`set region.save on|off` (off by default; saved) decides where a region the radio learned
([auto-scope-guide.md](auto-scope-guide.md)) is kept. Off, it stays in memory: after a start the
radio learns it again, within about a minute where repeaters answer (it asks 30 s after the
start), else at the next beacon, 5 to 10 minutes. On, it is written to flash too, at most once
every 10 minutes, and is there at once after a start. A region the owner set is always written.
`get region.save` shows the setting with these timings. A settings file from lou-22 that holds a
learned region is read once and written without it.

## A clock that cannot be the present

`CMD_SET_DEVICE_TIME` (6) sets the clock forward only, as stock, except when the radio's present
clock cannot be the present (after 1 January 2050, or more than ten years after the image's build
day): then it takes an earlier time too, so an app can mend a radio whose clock ran ahead. A
contact stamp that cannot be a time is read as 1 March 2026, so the contact is still listed, and
it no longer sets the clock at start. The repeater side and the reasons are in
[upkeep.md](upkeep.md), "A clock that cannot be the present".

Every answer is at most 160 characters. An error starts with `Error`.
