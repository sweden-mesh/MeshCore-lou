# Auto-scope: the declared domain on the wire

A repeater can declare the routing domain it belongs to: the scope a companion near it should
put on what it originates when nothing else sets one. This page specifies the three things that
travel: the declaration's fingerprint in the advert, and a request and reply that let a
companion learn the name. The reasoning is in
[`documentation/design.md`](../documentation/design.md).

NOTE: all 16 and 32-bit integer fields are Little Endian, as in [payloads.md](./payloads.md).

## The declaration

```
region client-default <name>      declare (the region must exist, see below)
region client-default             show the value and whether it is in effect
region client-default <null>      clear
region client-default <check>     ask the neighbours once (see "The exchange")
```

One shared value per routing domain, the same on every repeater in it (`se` in Sweden, `onqc`
in Ontario and Québec). It is not the repeater's county or town: a direct message with no
known path floods on the sender's default scope, and its reply floods on the recipient's, so a
local value would break direct messages between localities. There is no automatic value. A
repeater with no declaration takes no part: it sends no fingerprint and answers no request.

The declaration is refused, and an existing one stops being in effect, unless the name is:

- a region in the repeater's own table, matched exactly (not by prefix);
- flood-allowed there (`region allowf`);
- not the wildcard `*`;
- not a private region (a name beginning with `$` takes its key from the key store and
  cannot be learned from its name);
- at most 30 characters.

`region denyf <name>` and `region remove <name>` clear the declaration when they act on the
declared region. A `region load` that leaves it out, or leaves it flood-denied, suspends it
until the region is back. `region default` is a separate setting and is never touched.

The declaration is kept in its own file, `/autoscope`, not in the region map's file, so that
a build without auto-scope cannot erase it on its next `region save`:

| Field   | Size (bytes) | Description                              |
|---------|--------------|------------------------------------------|
| version | 1            | `1`                                      |
| len     | 1            | name length, 1..30                       |
| name    | len          | the region name, without a leading `#`   |

A file with another version, a length out of range, a length that disagrees with the file
size, or a character a region name cannot hold is ignored, which leaves the repeater without
a declaration.

## The fingerprint in the advert

While a declaration is in effect, the repeater's advert carries two bytes in the `feature 2`
field of the appdata (`ADV_FEAT2_MASK`, 0x40), which was reserved and unused:

```
key = sha256("#" + name)[0:16]          the region's transport key, as for the scope itself
fp  = key[0] | key[1] << 8              0 is sent as 1
```

0 means "no declaration" and is never sent. The field exists only to detect change: a
companion holding a domain whose fingerprint differs from what a repeater advertises asks
again. Every parser since the field was reserved already skips it, so an old companion reads
the name whole.

**It costs two bytes of the name.** The appdata holds 32 bytes. With a position (9 bytes of
flags and position) the name keeps 21 bytes instead of 23; without one, 29 instead of 31. A
longer name is cut in the advert, and `region client-default <name>` warns when that will
happen.

## The exchange

A zero-hop request from a companion to every repeater in earshot, and a public, unencrypted
reply from each repeater with a declaration in effect. Both are `PAYLOAD_TYPE_CONTROL` packets
with the sub-type in the upper 4 bits of the first byte ([payloads.md](./payloads.md),
"Control data").

### AUTOSCOPE_REQ (sub_type 0xC)

| Field | Size (bytes) | Description                                     |
|-------|--------------|-------------------------------------------------|
| flags | 1            | 0xC (upper 4 bits); lower 4 bits reserved, 0    |
| tag   | 4            | random, chosen by the sender                    |

### AUTOSCOPE_RESP (sub_type 0xD)

| Field      | Size (bytes) | Description                                   |
|------------|--------------|-----------------------------------------------|
| flags      | 1            | 0xD (upper 4 bits); lower 4 bits reserved, 0  |
| tag        | 4            | reflected from the request                    |
| key prefix | 4            | the first 4 bytes of the repeater's public key|
| fp         | 2            | the fingerprint, as in the advert             |
| len        | 1            | name length, 1..30                            |
| name       | len          | the declared name, without a leading `#`      |

A receiver ignores the reserved lower bits and any bytes after the fields above, so a later
version can add to either frame. A frame that is shorter than its fields, has `len` 0 or over
30, a name character a region name cannot hold, or a name beginning with `$` or equal to `*`,
is dropped.

### Rules

1. **Zero-hop only.** Both are sent with `sendZeroHop` (route DIRECT or TRANSPORT_DIRECT, no
   path) and never forwarded. A copy with a path is dropped (`Mesh::onRecvPacket` hands a
   control packet with the top bit set to the application only when its path is empty).
2. **Exempt from scope filtering.** A receiver handles both whatever transport codes they
   carry, and whatever its region map says about them, including a scope it does not know. They
   ask for nothing to be repeated, so a forwarding policy does not apply to them, and a
   repeater must never be configurable into refusing the exchange that bootstraps scoping.
   `Mesh::onRecvPacket` already delivers a zero-hop control packet before any region check;
   this rule makes that a requirement rather than a consequence.
3. **Who answers.** A repeater answers only while it has a declaration in effect and its
   forwarding is on (`set repeat on`). Otherwise it stays silent, as it does for
   DISCOVER_REQ.
4. **How often.** Each repeater answers at most 4 requests in any 120 s, the same limit as
   DISCOVER_REQ and with its own counter. A request it does not answer costs it nothing: the
   limit is counted only when it would answer.
5. **When.** After a random delay of up to four times its normal retransmit delay
   (`getRetransmitDelay() * 4`), as for DISCOVER_RESP, so that repeaters in earshot of each
   other do not answer on top of one another.
6. **Every repeater answers.** There is no suppression between repeaters: a companion at a
   domain boundary counts the answers to find the majority.
7. **Public on purpose.** Every node that hears a reply may use it, whatever its tag. A
   companion that overhears another's exchange need not ask, so one exchange serves every
   companion in earshot.
8. **A repeater may ask too.** `region client-default <check>` sends one request (`<` and `>` are never part of a region name, so any region, `check` included, can be declared), at most one
   every 120 s, and the replies it overhears let `region client-default` report neighbours
   that declare a different domain, from the replies of the last hour.

### Cost

At SF8, BW 62.5 kHz, CR 4/8 with the 32-symbol preamble used at SF8, the request (7 bytes on
the air) takes about 0.28 s. A reply takes about 0.35 s for a two-letter name (16 bytes) and
about 0.57 s for a 30-character one (44 bytes). One exchange with N repeaters in earshot
therefore costs about 0.28 + 0.35 N seconds; the per-repeater limit bounds any one repeater's
answers to 4 x 0.57 = 2.3 s in 120 s however often it is asked.

### The repeater's beacon

A repeater with a declaration in effect and forwarding on also sends its reply unasked, with tag 0: the
beacon. A companion that only listens learns the domain within one interval, without asking and
whatever the repeater's advert interval (often 6-12 h, much too rare for a passing car).

- **When.** Once per interval, at a random point of the interval's second half.
- **Who.** Each repeater counts the replies with its own fingerprint it hears in the interval, beacons
  and answers alike. After hearing 2, it skips its turn. An area then carries about 2 beacons per
  interval however many repeaters it has; a lone repeater beacons every time.
- **How often.** `region beacon <minutes>`: 0 (off) or 5 to 1440, default 10; `region beacon` shows it.
  It is kept in `/autoscope` with the declaration (file version 2: `[2][len][name][minutes u16 LE]`; a
  version-1 file reads as 10). Clearing the declaration resets it to 10.
- **Cost.** A beacon with a 6-character name is 20 bytes on the air, about 0.38 s (see Cost above). At
  the default 10 minutes an area carries about 12 an hour, 4.6 s (0.13 % of the channel); at the
  5-minute minimum, 9.1 s (0.25 %).

### The companion learns its default scope

On by default. A companion learns while its owner has set no default flood scope. The state is kept
beside the name (`default_scope_auto`): 0 pinned, a name the owner set (0 with no name, an untouched
companion, learns); 1 learning; 2 off. A real name from the app pins it. The name `<auto>` (`<` and
`>` are never in a region name) turns learning on and asks once (at most once a minute). An explicit
null from the app turns learning off and leaves sends unscoped.

- **Only the default scope.** A scope the app sets for its sends (`CMD_SET_FLOOD_SCOPE_KEY`) is
  never touched.
- **It listens.** It sends one request about 30 s after boot and otherwise learns from the beacons
  and from every reply it overhears.
- **What it adopts.** One vote per repeater among the replies heard in the last 30 minutes; the most
  votes win at once. A tie that includes the value held keeps it; another tie goes to the higher
  summed SNR, then the lower fingerprint. A reply whose name does not give its fingerprint is
  ignored. Replies are stamped with a clock that counts from boot, so an RTC the app sets cannot age
  or revive them.
- **When it lets go.** A learned domain is dropped, and sends go unscoped again, after 3 hours with
  no reply heard. It is also dropped at once after 2 scoped sends in a row that no repeater passed on
  within 15 s, while relayed traffic was heard in the last 10 minutes: the repeaters here do not
  carry it. A domain dropped this way is not taken again for 30 minutes. The failed send is not
  repeated.
- **Flash.** A change is used at once. A learned domain is kept in RAM only: the settings file is
  written without its name and key, so a restart learns again (the request about 30 s after boot,
  else the next beacon, 5-10 minutes). The lou companion's `set region.save on` writes it too, at
  most every 10 minutes (`helpers/RegionSave.h`). A pinned name is always written. A file that
  already holds a learned domain is read once and then written without it.
- **The app.** Region requests and replies are passed to the app as `PUSH_CODE_CONTROL_DATA`, as
  stock companion 1.19 passes every control packet (lou-22 kept them back; lou-23 does not).
  `CMD_GET_DEFAULT_FLOOD_SCOPE` gains one byte after the key: 0 pinned, 1 learning. While learning
  with nothing learned yet, the name is `<auto>` and the key is null (sends stay unscoped). A null
  default (learning off) is still the one-byte reply, as before.
- **With no declaring repeater around** it sends its one request after boot and nothing else: no
  adoption, no flash write, nothing to the app.

### Mixed firmware

| repeater | companion | what happens |
|---|---|---|
| old | any | no fingerprint, no answer: the companion hears nothing and keeps what it has |
| new, no declaration | any | as old |
| new, declaring | old | the advert's extra field is skipped; its app gets the beacons as control data and ignores them |
| new, declaring | new | the beacon and the exchange as above |

### Why a new pair of sub-types

DISCOVER_REQ and DISCOVER_RESP (0x8 and 0x9) are close, and a flag in DISCOVER_REQ could ask
for the domain. But companion firmware hands every control packet it hears to the app as it
is (`PUSH_CODE_CONTROL_DATA`), and apps parse DISCOVER_RESP by its length. Extra bytes there
could break them. A new pair is invisible to apps that do not know it. Sub-types 0xA and 0xB
are used by the MeshCore-observer fork's mesh report.
