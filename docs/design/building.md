# Building

Building is the core loop (see [the game brief](../game-brief.md)). Players build Structures out of Parts, and
everything built, from a wall to a working terminal, goes through one placement path, one Save and one Replication
path. Terms are in [`GLOSSARY.md`](../../GLOSSARY.md), under Building.

## How it plays

### Structures

- A Structure grows out of exactly one Root Part, which fixes its 1 m cube grid. A Root Part goes on upward-facing
  level ground (within about 30° of up) at any position, upright, at the view's yaw snapped to 15°. It can also be
  aimed at any face of another Structure's Part, then held and nudged clear of it, since it is refused while it
  overlaps one (resting on top only touches, so that is allowed). `=` and `-` raise
  and lower it by 0.25 m (the Height Offset), never below the ground.
- Every Part fills whole Cells, in any of the 24 axis-aligned orientations, and joins only where Connection Points
  meet facing each other. A face with no Connection Point can't be built on: a wedge's slope, a Door's way through.
- Structures stand still. Nothing pushes them, and gravity doesn't act on them. Avatars walk on them and collide with
  them.
- Structures never merge or overlap. A new Part joins only the Structure whose Part was aimed at, and a placement that
  would overlap another Structure's Part, or any Avatar (including the placer's own), is refused.
- Removal never splits a Structure. Removing a Part is refused if any remaining Part would lose its path back to the
  Root Part, so Structures come apart from the outside in. The Root Part goes last, and removing it ends the Structure.
- Building is unlimited and shared: any Part can be placed at any time, and any Player can remove anything.

### The modes

Build mode (B), Remove mode (Del) and Wire mode (V) exclude one another. Outside them, nothing a Player does adds or
removes a Part. Every edit acts on the Aim, within Interaction Range (10 m from the eye, set on the `avatar` prefab).

- **Build mode**: left click places the selected Part. Its Ghost shows where it will go, green when it would be
  accepted and red when refused, and every other Player sees it in a neutral tint. The selected Part attaches by one
  of its Connection Points facing the aimed face: R spins it 90° about that face, and T picks which Connection Point
  attaches. The orientation is kept between placements. One click places one Part. The Avatar is Flying: W and S move
  along the view, pitch included, so looking up and walking forward climbs, Space rises and Ctrl sinks straight up
  and down, and with no keys held it hovers. It flies the same way in Remove and Wire mode, and leaving the last of
  the three drops it back under gravity. Whether it flies goes with the Input Command, so the Server moves the Avatar
  the same way and Prediction stays in step.
- **Holding and nudging**: in Build mode, H holds the placement where the Ghost is, so it stays put while the Player
  looks or flies away. While held, the arrow keys and Page Up / Page Down Nudge it: up and down move it away from and
  toward the Player, left and right to their sides, along whichever of the Structure's axes is nearest the view, and
  Page Up / Page Down straight up and down. A Part moves one Cell a Nudge, at most 10 Cells along each axis from where
  it attaches. A Root Part moves 0.25 m along its own axes, within 10 m of where it was held, and Page Up / Page Down
  step its Height Offset. R, T, = and - and picking another Part of the same kind still work while held.
- **Flipping**: F turns which way a Part (not a Root Part) attaches, keeping it where it is: down, forward, right, up,
  back, left in turn, as the Player looks along the grid. Pressed with nothing held, it holds the Ghost first. It
  attaches to the Part right beside it that way when it can, so a Ghost in a floor/wall corner flips between standing
  on the floor and hanging on the wall; with nothing beside it that way, it stays on the held Part and is nudged to
  stay put, so a Part held on a cube's side and nudged onto its top flips to stand on it. A way nothing can attach to
  is skipped. Nudging can
  pass over gaps and through filled Cells, and the Ghost shows wherever it is. The rules apply only when the Player
  places: a nudged Part must be in reach, on free Cells, and meet a Connection Point of some Part of the Structure,
  though not necessarily the one it was aimed at. A click that places releases the Hold, and so do Escape, H, leaving
  Build mode, switching between the Root Part and any other Part, and the aimed Part going.
- **Remove mode**: left click removes the aimed Part. It is tinted to show whether removing it is allowed.
- **Wire mode**: see [Computers](computers.md#wiring).
- Escape leaves the mode, or first releases a Hold. Use (E) works in every mode.

Edits are Action Commands the Server validates with the same function the Client uses for its pre-check, so a refusal
is caught before sending. Placing isn't predicted: offline and while Hosting the Part appears on the same Tick, and on
a Dedicated Server after one round trip, with the Ghost staying up until it arrives.

### Part types

There are 29, picked from the hotbar ([Interface](interface.md#the-hud)) in this order:

| Group | Types |
|---|---|
| Blocks | `root`, `cube`, `wedge` (a 45° ramp, walkable) |
| Devices and Computers | `computer`, `screen`, `keyboard`, `vidstand` (Computer, Screen and Keyboard prewired), `drive` |
| Hub blocks | `hub_floor`, `hub_floor_marked`, `hub_wall`, `hub_ceiling`, `hub_ramp` (1 m up over 2 m) ([The hub](hub.md)) |
| Hub screens and computers | `wide_screen` (6×2), `small_screen`, `tiny_screen`, `computer_small` (with its own Screen), `console`, `console_controls`, `supercomputer` (20×5×20) |
| Lighting | `lamp`: a point light in the hub's wall light, which attaches by its back first, so on a wall it hangs at the top, along it; no collider, so an Avatar walks through it |
| Doors | `door_2x3`, `door_4x3`, `door_6x4`, `door_3x3` (the airlock's octagon: a 3 m square plate with an octagonal hole, one leaf that splits down the middle into two panels sliding sideways, and in its open state only the plate's four corners block, leaving the 1 m floor gap clear) |
| Buttons | `button`: a light-green plate, 0.4 m square, on the back of its Cell, which attaches by its back only and has no state ([Computers](computers.md#buttons)) |
| Railings | `railing_1`, `railing_5` (1 and 5 m), `railing_corner`: 1 m high along the middle of their Cells, a Lamp can sit on top |

A Part type is one prefab file under `assets/prefabs/parts/` with a `part` component (footprint, Connection Points,
optional state kind), so adding one is a JSON file and a mesh.

### Part state and Doors

- A Part type can name a state kind, and then every Part of it always has a state, which replicates reliably and is
  saved. Changing a Part's state changes only that Part and never rebuilds the Structure. The Door is the first and
  only kind so far ([ADR 0012](../adr/0012-part-state-is-a-per-structure-list-of-json-payloads.md)).
- A Player Uses a Door (E) to open or close it, in any mode, within Interaction Range. The HUD shows "E: open" or
  "E: close" and the Door is tinted. A Door asks for a target state, not a toggle, so two Players opening it at once
  both get an open Door.
- Closed, a Door blocks like a wall, its two panels meeting in the middle. Open, it becomes its frame only, and an
  Avatar can walk through at once, while the panels are still sliding into the jambs (about 0.4 s, Presentation only).
  Standing alone, an open Door's panels show past its sides; in a wall, the wall hides them.
- A placed Door starts closed. Removing a Door forgets its state. A Door joins only by its sides, top and bottom.
- A Player Uses a Button (E) the same way, within Interaction Range and in any mode: the HUD shows "E: press" and the
  Button is tinted. A press is a command the Server checks (the Part is a Button, in reach) and applies to the Button's
  Device, never a state: a Button has no Part state, and pressing it changes nothing in its Structure.
- A Door whose Part has a Wire to a Computer is Run by a Computer: no Player can Use it, `set_door` is refused on the
  Client and the Server with "Run by a Computer", and the HUD shows that text with no tint. It holds while the Computer
  is off or faulted. Cutting the Wire frees the Door, which keeps the state it had. A Door is wired like any Device,
  through its Door controller ([Computers](computers.md#door-controllers)).
- Closing a Door on an Avatar isn't refused. The character body pushes the Avatar clear, as checked at runtime.

## Open

- [Ships as a frame of reference](../../.scratch/backlog/issues/37-ships-as-a-frame-of-reference.md): Structures
  that move.
- [Aim at a Part's Cells, not its collider](../../.scratch/backlog/issues/45-aim-at-a-parts-cells.md)
- [Place on a Part's second Connection Point of one face](../../.scratch/backlog/issues/42-place-on-the-ramps-second-bottom.md)
- [Input-to-action maps](../../.scratch/backlog/issues/19-input-to-action-maps.md): the building keys are bound
  directly for now.
- [Lamps that switch](../../.scratch/backlog/issues/55-lamps-that-switch.md)
- Part icons on the hotbar, which need art, and categories in place of pages.
