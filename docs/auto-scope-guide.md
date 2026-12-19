# Auto-scope: a guide for repeater and companion owners

From lou-22 a repeater can tell the companions around it which region (scope) to use, and a
companion can learn it by itself. This page is the how-to. The wire format, every rule and the
reasons are in [auto_scope.md](auto_scope.md).

## Why

A message a companion sends with a region attached (a *scoped* message) is passed on only by
repeaters that carry that region. Without one it is passed on by every repeater that allows
unscoped traffic. Today each companion owner sets the default region by hand in the app, or never
does. With auto-scope the repeaters say what to use, and the companions follow, also when the owner
drives through several areas.

## The repeater side

Auto-scope is part of every lou-22 image that has the `as` code (the full image, `asarrc`). It does
nothing until you declare a region.

### Declare the region companions should use

```
region put se
region save
region client-default se
```

- The region must be on the repeater's own list and allowed to flood. `region client-default`
  refuses a name it does not know, a region with flood denied, a private (`$`) region and the
  wildcard, and says why.
- **Which value:** the region your companions' messages should travel in. In Sweden that is
  the country-wide `se`. The county regions (`se-jkp` and so on) stay on the repeater's own list
  and as its `region home`. A county value as the companions' default would stop direct-message
  replies at the county border, because a reply travels in the recipient's default region.
- `region client-default` shows the value, and adds `(inactive: …)` when it no longer holds,
  for example after `region denyf` or a region load without it.
- `region client-default <null>` clears it.
- A repeater with forwarding off (`set repeat off`) never answers or beacons, even with a value
  declared: a companion should learn only from repeaters that pass its messages on.

### The beacon

While its declaration holds and forwarding is on, the repeater sends a short beacon with the
region's name, so a companion that only listens learns it.

- Every 10 minutes by default, at a random moment of the interval's second half.
  `region beacon <minutes>` sets it: `0` turns the beacon off, otherwise 5 to 1440.
  `region beacon` shows it. It is kept with the declaration, and clearing the declaration sets it
  back to 10.
- A repeater that has already heard 2 beacons for its own region in the interval skips its turn.
  An area then carries about 2 beacons per interval however many repeaters it has; a lone
  repeater beacons every time.
- **Airtime:** a beacon for a 6-character name is about 0.38 s at SF8, 62.5 kHz, CR 4/8. At the
  default 10 minutes an area carries about 4.6 s an hour (0.13 % of the channel), at the 5-minute
  minimum about 9.1 s (0.25 %).
- The beacon is a zero-hop control packet: no repeater passes it on, and nodes that do not know it
  ignore it.

### Check your neighbours

`region client-default <check>` sends one request (at most one every 2 minutes). Afterwards
`region client-default` adds the neighbours that declare a different region, from the answers and
beacons heard in the last hour, for example
`client-default is se; 1 neighbour declares se-jkp`. Use it to find a neighbour with a different
value before your companions are pulled two ways.

### The advert

A repeater with a declaration in effect puts a 2-byte fingerprint of the region in its advert. It
costs 2 of the advert's bytes, so a long node name can be cut: `region client-default` warns when
that happens.

## The companion side

A companion learns its *default* region from the repeaters around it. It never touches a region the
app sets for its sends, and never one you set yourself.

### Which companion firmware has it

The lou companion images have it, from lou-22 (one image per companion board, Bluetooth and USB
together; see [companion.md](companion.md)). Every other companion works with lou repeaters exactly
as before; it just does not learn.

### On by default

- A companion whose owner has never set a default region learns.
- A default region you set in the app is *pinned*: it is never replaced.
- Setting the default region to the name `<auto>` turns learning on (and asks the repeaters once).
- Clearing the default region in the app turns learning off, and sends stay unscoped.

### What it does

- **At start:** one request about 30 seconds after boot. Otherwise it only listens: to beacons,
  and to every answer it overhears, also those to other companions' requests.
- **Choosing:** each repeater heard in the last 30 minutes has one vote, and the region with the
  most votes wins at once. A tie keeps the region it has.
- **On the move:** the new area's beacons outvote the old one within about one beacon interval
  after the old answers age out.
- **When it lets go:** after 3 hours without hearing any region, the learned region is dropped and
  sends go unscoped. It is also dropped at once when 2 scoped messages in a row get no repeat
  within 15 seconds while repeaters were heard relaying in the last 10 minutes: the repeaters there
  do not carry it. A region dropped that way is not taken again for 30 minutes.
- **Flash:** a change is used at once. A learned region stays in memory only, unless the owner
  sends `set region.save on` (lou companion); then it is saved at most every 10 minutes. Without
  it, a restart learns again: within about a minute where repeaters answer the request sent 30 s
  after the start, else at the next beacon (5 to 10 minutes). A region you set yourself is always
  saved.
- **With no repeater that declares anything:** the one request at boot, and nothing else: no
  change, no flash write, nothing shown in the app.

### What the app shows

The app reads the default region as before. The answer has one more byte after the key:
0 pinned, 1 learning. While learning with nothing learned yet, the name is `<auto>` and the key is
empty (sends are unscoped). Region requests, replies and beacons also reach the app as control
data, as every stock companion passes them, so an app can show what is announced nearby.

## Mixed firmware

| repeater | companion | what happens |
|---|---|---|
| without auto-scope | any | nothing changes |
| with auto-scope, nothing declared | any | nothing changes |
| declaring | without auto-scope | the advert's extra field is ignored; the app may get the beacons as control data and ignores them |
| declaring | with auto-scope | the companion learns the region |

## Tested on the air (2026-12-02)

Two lou-22 repeaters and one learning companion, with throwaway regions:

| case | result |
|---|---|
| both repeaters declare `test` | the companion learned `test` within one 5-minute beacon interval, without transmitting |
| one switches to `test2` (a 1-1 tie) | the companion kept `test`; each repeater reported the other's region |
| both declare `test2` | the companion switched within one interval |
| all declarations removed | the companion dropped `test2` about 3 hours after the last beacon |
| `test` made a dead end (`region denyf test`), two scoped adverts | kept after the first miss, dropped at once after the second |
| `test` allowed again | not taken back within 30 minutes, taken back after |
