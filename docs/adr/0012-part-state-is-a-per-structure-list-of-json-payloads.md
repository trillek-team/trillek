# Part state is a per-Structure list of JSON payloads

A Part type with state names its state kind in its prefab's `part` component (`"state": "door"`). Each Structure keeps
one `PartStates` list beside its `PartList` and `WireList`: an entry `{anchor, payload}` for every Part whose type has
state, where the payload is a JSON string only that kind reads. The Server makes a Part's entry with its kind's default
when the Part is placed and drops it when the Part is removed, so a stateful Part always has one, and an entry no kind
can parse is refused. The list is Stream Replicated as a List Delta like the other two, so state reaches Clients with no
channel of its own, and a change to state alone updates the Part in place instead of respawning it. A `PartEntry` stays
`{type, anchor, orientation}`.

The Save writes each payload as a nested JSON object, not an escaped string, so it stays readable and hand-editable for
the Seed's tooling. A Structure with no `part_states` loads with default entries, so adding the list needs no
`version` bump (ADR 0009).

A Client changes state only through a Command of that kind, such as `set_door{structure, anchor, open}`, which the
Server turns into a payload. There is no generic Command carrying a payload, which would let a Client write any state
into any Part. Use (E) maps the aimed Part to the Command that fits it, as it already maps a Keyboard to `EnterFocus`.

## Considered options

- **A `state` field on `PartEntry`**: rejected. It fits a Door's open flag but not richer state such as a Computer's,
  and every state change would look like a changed Part to building and replication.
- **One typed list per kind (`DoorStates`, `ComputerStates`, ...)**: rejected for now. It is reflected end to end, but
  each kind of state means a new component, save member and replication registration. A payload keeps the mechanism
  one list wide, at the cost of each kind parsing its own JSON.
- **Sparse entries (absent means default)**: rejected. Richer state has no default worth leaving out, so every
  stateful Part has an entry.
