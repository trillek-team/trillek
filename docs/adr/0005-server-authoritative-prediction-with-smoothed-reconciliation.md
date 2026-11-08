# The Server is authoritative; the Client predicts and smoothly reconciles

The Server's value for a Replicated Component always wins. The Client predicts its own entity by applying
unacknowledged commands, and reconciles when an update arrives by smoothing toward the Server's value, not by an
immediate jump. A deviation above a configurable threshold snaps instead. Remote entities are interpolated between
received states and extrapolated when no newer state has arrived. Extrapolation is limited by a configurable duration;
once it passes, the entity snaps back to its last known good state, because a de-sync has probably happened.

The Client never sends state upstream. Its only path to the Server is commands, so a Client-local fact the Server needs
to know about requires a new command, not a replicated component.

Smoothing and snapping thresholds are configuration, so they can be tuned without code changes. Components written
around this model assume the Server may overwrite their value at any update.

## Amended 2026-11-12

Amended when Phase 3 tested this ADR against its Commands and Replication decisions (see
`.scratch/phase3-netcode/issues/06-prediction-against-adr-0005.md`). The Server stays authoritative, the Client still
predicts its own entity by applying unacknowledged commands, and the remote-entity rules stand. What changed:

- **Smoothing is Presentation only.** After a correction, the simulation state is exactly the corrected result. Only
  the rendered entity and camera carry a visual offset that decays each Frame. Above a configurable snap distance,
  the offset is dropped and the view jumps. "Smoothing toward the Server's value" read as easing the simulation state
  itself, which would feed into the next prediction and fight the replay.
- **Reconciliation replays.** Taking the Server's value alone would throw away every command the Server hasn't
  acknowledged yet. See [Reconciliation](#reconciliation).
- **Prediction is narrow.** Each predicted component names what Reconciliation may correct. For the Avatar, that's
  position and velocity, never the look, which the Client is the source of.

## Reconciliation

- **History**: After each Tick, the Client stores the Input Command and the predicted state in a history ring keyed
  by its Client Tick (configuration, starting at 64 Ticks).
- **Detection**: When a snapshot message acknowledges command N, the Client compares the Server's state with
  history[N]. A difference within the tolerance (configuration, starting at 1 cm) is ignored. A larger one is a
  Misprediction.
- **Replay**: On a Misprediction, the Client sets the predicted state to the Server's and replays commands N+1 to
  now. When N has already left the ring, it takes the Server's state with no replay.
  - The replay re-runs only the predicted entity's own movement, not the whole fixed step, so no other physics body
    is stepped twice.
  - It starts from the Server's state, so the Client never saves and restores its own physics state.
- **The Server's queue**: The Server's underflow repeats and overflow drops show up as ordinary Mispredictions. The
  Client never models the Server's queue.
- **Predicted Action Commands**: State changed by a predicted Action Command (Focus in Phase 3) carries the Client
  Tick of the last such command the Server handled, rejections included. The Client adopts the replicated value only
  once that number reaches the last one it sent.

## Considered options

- **Smooth the simulation state toward the Server's value**: rejected. The eased value feeds the next prediction, and
  that fights the replay.
- **Snap with no smoothing**: rejected for the Avatar. Over the internet, every underflow repeat on the Server moves it
  about 12 cm, which pops visibly.
- **Replay by re-running the whole fixed step**: rejected. It steps every physics body again, which is wrong once
  anything dynamic exists. Kept as the fallback if a narrow replay can't match the Server's step, together with
  saving and restoring the character's physics state.
- **Correct the look as well**: rejected. The Client is the source of `ViewAngles`, and snapping the camera to an
  older direction is the worst correction there is.

## Remote entities, tested 2026-11-12

Phase 3 tested the remote-entity rules and kept them unchanged (see
`.scratch/phase3-netcode/issues/10-remote-avatars.md`). Interpolation runs at one Playback Clock that trails the newest
Snapshot by a configurable number of Snapshot intervals. Only position extrapolates, and when the Extrapolation limit
passes, the snap back to the last known good state is instant, bypassing Presentation's decaying offset: stale data
should look stale. Holding the extrapolated pose instead was considered and rejected.
