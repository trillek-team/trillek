# Space Positions are doubles relative to a Render Origin

An entity with no parent (a Structure, or an Avatar in open space) holds its position as a Space Position: a `double`
per axis, behind one named Trillek type (such as `LargeVec3 = glm::dvec3`), with no precision switch. Everything
inside a Structure stays in small local floats (ADR 0014). Supported space is bounded at ±10 AU from the origin, where
a double's step is at most 0.24 mm, asserted in Debug. A Client draws relative to its Render Origin, the Space
Position of the viewer's Structure or of the viewer in open space: each Frame, before the Framework composes
`WorldTransform`, it writes the float difference between the two into the entity's `Transform` position. That position
is for drawing only. A Server has no Render Origin and leaves it zero, asserted in Debug. No Space Position is ever
rebased. Jolt stays a float build: an open-space Avatar's private world re-centers on it each tick, and the tick's
motion is folded into its Space Position. Saves and Snapshots carry Space Positions as plain JSON doubles.

We chose double over the research's lean toward int64 fixed point because one bounded solar system doesn't need more
than sub-mm precision, a double needs no custom arithmetic or glm interop, and the one named type keeps a later swap to
fixed point in one place. Camera-relative composition keeps the renderer, audio and lights in floats with no change,
where a per-Client floating origin would shift stored positions and fight replication.

## Considered options

- **Int64 fixed point** (2⁻¹⁶ m step): exact, the same everywhere, and exact through Flecs JSON, but a custom type and
  its glm conversions for a range Trillek won't use. Rejected for now; the named type leaves the door open.
- **Integer cell plus float offset** (Unreal tiles, `big_space`): adds cell crossing and renormalizing, with no gain
  at one solar system's size. Rejected.
- **A compile-time float/double switch**, like Jolt's `Real`: a float build gains no range over `Transform`, so nothing
  would choose it. Rejected.
- **`JPH_DOUBLE_PRECISION`**: needs an overlay port, and Jolt still keeps velocities, rotations and the broad phase in
  float. Rejected; physics never sees a large number.
- **A stored floating origin** (KSP): hard in multiplayer, since each Client wants its own origin. Rejected.
- **Space Position and Render Origin in the Framework**, composed there: rejected. Feeding the Framework a small float
  `Transform` needs no change to it, and no other game needs the range. They can move there if one does.

## Consequences

- A Server's private physics world for an Avatar in open space relies on that zero: a derived position would put its
  character far from Jolt's origin.
- Flecs JSON writes 10 fractional digits, so a Space Position loses anything below 10⁻¹⁰ m in a round trip. Nothing
  compares one bit for bit; Prediction and tests compare with a tolerance.
- On a Server, every entity in open space composes as if it sat at the origin, so `WorldTransform` never feeds gameplay
  across Reference Frames; that reads Space Positions or Reference-Frame-local positions.
- A handoff between Reference Frames converts between a Space Position and a local `Transform`.
- `StructurePose`'s float origin gives way to the Structure's Space Position; old saves break and the hub Seed is
  regenerated.
- The renderer's 1000 m far plane is a separate limit this does not lift.

Decided in the Moving Structures map, ticket _How positions become large enough for a solar system_
(`.scratch/moving-structures/issues/05-how-positions-become-large-enough.md`).
