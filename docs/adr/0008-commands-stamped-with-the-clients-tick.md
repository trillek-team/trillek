# Commands are stamped with the Client's Tick, not a synced Server Tick

Every Command carries the number of the Client Tick it belongs to: an Input Command the Tick it was taken as it
started (`FixedStepState::tick`), an Action Command the Tick counter as it was issued, which is the next Tick to run.
Numbering starts over with each connection. The Client never learns or estimates the Server's clock, and doesn't run
ahead of it.

The Server keeps a queue per Player (`src/netcode/server/command_queue.hpp`) and applies one Input Command per
Server Tick, the lowest-numbered one queued. It drops duplicates and anything at or below the last applied, repeats
the last applied one when nothing is queued, and drops the oldest past a cap of 4. An Action Command is applied just
before the Input Command with the same number, or at the start of the next Tick if that one is already applied. So
the two Ticks are matched by order, not by time: the Server's Avatar applies the Client's Commands in the Client's
order, and each Snapshot message reports the last number applied, which is all Prediction needs to know what to
replay.

This keeps the wire and the Client free of any clock: a Client stamps what it did, and only the queue decides when
the Server does it. With no loss the Server's Avatar ends exactly where the Client's does, which the Netcode Harness
checks. Pause shows the scheme holds even with a stopped clock: Pause and Resume carry the number of the first Tick
they affect, and the Server applies them at the start of a Frame as well as a Tick, so a paused world still takes
its Resume.

## Considered options

- **Overwatch-style stamping against a synced Server Tick**: rejected. The Client runs ahead of the Server by its
  latency plus a margin, stamps each Command with the Server Tick it should land on, and the Server speeds the Client
  up or slows it down (time dilation) to keep the queue just full. It mainly pays off for lag compensation (rewinding
  the world to what a shooter saw), which Trillek doesn't need, and it costs a clock-sync protocol, a dilation loop and
  their tuning before anything moves.
- **Stamping with wall-clock time**: rejected; it needs synced clocks too, and Ticks are the unit both worlds simulate
  in.

## Consequences

- No jitter buffer: a late Input Command makes the Server repeat the last one and apply the late one after, so under
  jitter the Server's Avatar can run a Tick ahead or behind; Reconciliation corrects the Client. A jitter buffer or
  time dilation later is a change to the queue alone.
- A backlog of Input Commands is bounded by the queue's cap, which bounds the input latency it adds.
- Action Commands with the same number as an Input Command apply before it, so a keystroke sampled in a Frame lands
  before the Tick that Frame runs.
- If lag compensation is ever needed, this decision is the one to revisit.
