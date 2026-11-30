# The forwarding filter

> In every image of this fork with upkeep, from lou-21 ([upkeep.md](upkeep.md)). Off until a rule
> is added: with no rules the node forwards as upstream does. The Wio-E5 mini's `rc` image has no
> filter, for want of flash (`NO_FORK_FILTER`).

Up to 8 rules decide which packets this repeater does not pass on. Each rule is a set of
conditions that must all hold. A new rule is a **dry run**: it counts what it would drop and drops
nothing. Once the count shows it does what was meant, `filter on <n>` makes it drop. Only forwarding
is filtered: what the node hears, answers and sends itself is not. The rules are kept in `/filter`
and are set, read and switched over the command plane like any other admitted setting (operator
2026-11-30), as well as on the console.

| condition | holds for |
|---|---|
| `type=<name>` | one payload type: `advert`, `txt`, `grp`, `data`, `req`, `resp`, `ack`, `anon`, `path`, `trace`, `multi`, `control`, `raw`, or its number 0-15 |
| `route=flood` / `route=direct` | flooded or source-routed packets |
| `hops>N` | a path that already holds more than N hops (0-63) |
| `unscoped` | a flood without a transport code, that is without a region |
| `from=<hex>` | 2-8 hex digits: the start of an advert's sender key, else of the path's first hop (the repeater that sent it first) |
| `reserve=P` | only while the channel has been busy at least P per mille (1-1000, as `get retx` measures it) and the packet is not scoped to the region home or below it: the home region keeps its airtime |

```
filter                         > 1 dry 14, 2 on 3         rule, mode, packets matched since boot
filter <n>                     > 1 dry type=advert hops>3, 14 matched
filter add <conditions>        OK - rule 1, dry run: type=advert hops>3
filter on <n>                  drops what it matches
filter dry <n>                 counts only
filter del <n>
filter clear
```

A rule never looks at signal strength: weak traffic is data for the mesh, and a filter that drops it
by SNR would hide the marginal links a map exists to show. An advert storm from one sender is also
`set advert.limit` ([upkeep.md](upkeep.md)), and a region this repeater should not forward at all
is upstream's `region denyf`.
