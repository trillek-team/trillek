# Replication is opt-in, delta-based, and serialized as JSON

Flecs state is sent Server to Client as JSON from reflected components, replacing legacy protobuf. Only components that
opt in with an explicit replication marker are sent, so Local Components can never leak by default. The Server keeps
a Baseline per Client and sends Delta Updates against it. Full Syncs happen on join, on reconnect, and when a Client
falls too far behind to receive a Delta Update.

A reflection-driven binary encoder is the fallback if JSON proves too slow or too large. Switching encoders should not
change which components replicate, so the marker, the Baseline and the sync cadence stay separate from the encoding.
Commands go through the same encoding seam.

## Amended 2026-11-12

Amended when Phase 3 chose GameNetworkingSockets as its transport (see
`.scratch/phase3-netcode/issues/05-replication-against-adr-0004.md`). The opt-in marker, the Baseline, Delta Updates
and Full Syncs stand. What changed:

- **The acknowledgement** is no longer a base packet header. The library numbers, acknowledges and resends packets
  itself, so the hand-made header, its sequence numbers and the specialized header for authentication are gone. See
  [Acknowledgement](#acknowledgement).
- **Two replication modes**, Snapshot Replication and Stream Replication, chosen per component, because the library's
  reliable-ordered lanes make a second way to send state cheap. See [Replication modes](#replication-modes).
- **The fallback encoder** is a binary encoder that walks Flecs reflection, not protobuf. Protobuf would need schemas
  that drift from the component definitions, the same reason a hand-written replication list was rejected.
- **No periodic Full Sync by default.** A correct snapshot-delta scheme does not drift, and a periodic Full Sync would
  resend every Screen's buffer. The interval stays configurable, off by default.

## Considered options

- **Replicate every reflected component**: rejected; leaks Server-only state and bloats messages.
- **Hand-written replication list in the Module that does the syncing**: rejected; it drifts from the component
  definitions.
- **Every Delta Update on a reliable lane**: rejected; one lost packet stalls movement behind it.
- **Every Delta Update on an unreliable lane**: rejected; byte buffers such as a Screen's would need acknowledgement
  tracking for state that changes rarely and must not skip a step.
- **Protobuf as the fallback encoder**: rejected; see the amendment above.

## The marker

A component opts in where it is registered, by adding a `(Replicated, Snapshot)` or `(Replicated, Stream)` pair to its
component entity. The replication system finds Replicated Components by querying component entities at runtime. A
Stream Replication component may register its own delta functions alongside the pair.

## Replication modes

- **Snapshot Replication** (unreliable lane) is for state that changes continuously, such as transforms. The Server
  keeps, for each Client, a ring of the states it sent, indexed by Server Tick (configurable, starting at 32). Each
  Delta Update is computed against the entry the Client last acknowledged, so a lost Delta Update is covered by the
  next one.
- **Stream Replication** (reliable-ordered lane) is for state that changes rarely or in bursts and must not skip a
  step, such as a Screen's output and Focus. The Baseline advances as the Server sends, with no acknowledgement.

## Delta Updates

A Delta Update can create and destroy entities, add and remove Replicated Components, and change their values.
Values go whole-component, except for a Stream Replication component with its own delta. The Server finds changes by
encoding each Replicated Component once per send and comparing the bytes with the Baseline each Client holds.

Snapshot messages go every N Ticks (configurable, starting at 2). Each carries its Server Tick and, for the receiving
Client only, the number of the last Input Command the Server applied for that Client's Player. A Client applies
received state as its next Tick starts, never mid-Tick.

## Network Ids

The wire never carries Flecs entity ids, which differ per world. Each replicated entity has a Server-assigned Network
Id, a counter that is never reused within a Server's run. Level entities, which both worlds load, are bound to their
Network Id by level path. Entities the Server spawns name a prefab, and the Client instantiates its own prefab of that
name, so each side adds its own Local Components. Bindings and spawns travel on the reliable lane, so a Client never
receives state for an entity it cannot place.

## Acknowledgement

Each Input Command message carries the Server Tick of the newest Snapshot Replication message the Client has
received. The Server computes that Client's next Delta Update against the state it sent at that Tick. Stream
Replication needs no acknowledgement. The library does not tell the application that an unreliable message arrived,
so the Client saying so is the only way the Server learns it.

Two details make that sound (added with the first Commands slice):

- **A split send is acknowledged only whole.** One send split across messages shares a Tick, so each message also
  carries its part number and the count, and the Client acknowledges the Tick only once every part has arrived.
  Otherwise the Server would compute against state the Client never fully had.
- **Each Delta Update names its Baseline's Tick**, and the Client keeps its own ring of the states it rebuilt, applying
  each Delta Update to the one it names. Applying it to whatever the Client holds instead would miss a value that
  changed in a send the Server never learned arrived and then changed back. The Client then writes to its world only
  what differs from what it holds.

## Full Syncs

For Snapshot Replication, a Full Sync is a Delta Update against the Baseline a Client starts with. That Baseline is
empty for spawned entities. For level entities it is the state the level loaded with, which the Server records as it
binds them: a Client that loaded the same level already holds it, so level geometry never travels and a level entity
is sent only once it differs from the level. The Full Sync is sent unreliably and repeated every send until the
Client acknowledges one. For Stream Replication, it is the full value, sent once on the reliable
lane.

## Full Sync triggers

Connection and authentication state changes always trigger a Full Sync for that Client. So does an acknowledgement
older than the oldest entry in the Client's ring, or no acknowledgement yet. Triggers are a registry of event
handlers, each deciding whether a given event requires a Full Sync for a given Client, so new triggers can be
added without touching the Module that does the syncing. This is the Observer pattern. The Framework's Flecs observers
are the likely mechanism.

## Full Sync interval

The periodic Full Sync interval is configurable and off by default. It can be turned on if drift ever shows up.

## Amended 2026-11-15

Amended when Phase 4 decided how Structures replicate (see
`.scratch/phase4-building/issues/09-how-structures-replicate.md`):

- **Stream messages are split.** One Stream send is split into reliable messages under a cap (64 KB by default,
  configurable), and a Stream delta that is a list of entries splits at entry boundaries, so a large Structure's Full
  Sync never needs one oversized message. The reliable-ordered lane means the parts need no numbering or
  acknowledgement. The transport seam reports the largest reliable message it carries, and the cap stays under it.
- **Bindings are not only for level entities.** An entity the Server didn't spawn but both worlds build at the same
  path, such as a Device inside a placed Part, is bound to its Network Id by that path whenever it appears, on the
  reliable lane after the state that creates it.
