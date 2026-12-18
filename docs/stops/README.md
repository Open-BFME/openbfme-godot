# New stops

A new stop gets its own file here, `S-<number>.md`, holding its one row in the format of [../STOPS.md](../STOPS.md):

```
| S-<number> | code | Area | Gap | Reported by | Pinned by | Blocks | Cheapest resolution |
```

Anything longer goes below the row. Take the next free number after the highest in `STOPS.md` and this folder, and check the result with
`python3 tools/stops_count.py`. The rows already in `STOPS.md` stay there; edit them in place.
