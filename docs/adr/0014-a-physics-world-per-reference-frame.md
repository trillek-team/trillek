# A physics world per Reference Frame

Each Reference Frame gets its own Jolt `PhysicsSystem`, simulated in that Reference Frame's local space. A Structure's
world holds its Parts, as static bodies placed once, and the Character Bodies of the Avatars inside it. An Avatar in
open space gets a private, empty world centered on itself, kept although nothing is in it yet so that collisions in
open space can come later. A character lives in the world on its own entity if it has one, else in its nearest
ancestor's, and an Avatar in a Structure is a `ChildOf` it, with a local `Transform`. A Structure's motion never
reaches Jolt: it is applied only when composing `WorldTransform`, so Avatars inside feel the Structure's Gravity and
nothing of its acceleration or rotation.

We chose this because Structures must move millions of km from the origin, and Jolt keeps velocities, rotations and the
broad phase in float even with `JPH_DOUBLE_PRECISION`. Jolt's own advice for space is several float systems, each near
its origin. It also leaves building, removing and wiring unchanged in local terms, and makes frame-relative Prediction
fall out naturally.

## Considered options

- **One world, with kinematic Parts or a compound body per Structure** (Space Engineers): rejected. It doesn't solve the
  distance from the origin by itself, it moves every Part each tick, and the Character Body must add ground velocity.
- **One world with a ship-relative carry around the step** (Jolt's `CharacterSpaceShipTest`): rejected for the same
  distance problem, and it still needs a rule for leaving the ship.
- **Shared open-space "bubbles"** that nearby Avatars join and leave: deferred. They would let two Avatars in open space
  bump into each other, but they need join, split and rebase rules. A bubble would only be a Reference Frame shared by
  several Avatars, so it can be added later.

## Consequences

- Nothing collides across Reference Frames: Structures pass through each other, Avatars in open space pass through each
  other, and Aim, building and Focus reach only into the Avatar's own Reference Frame. So a Structure's Reference Frame
  must take in an Avatar at least its `InteractionRange` (plus a margin) beyond the hull, before it touches the hull
  or could Aim at an outside button.
- A Jolt `CharacterVirtual` is bound to one `PhysicsSystem`, so an Avatar changing Reference Frame has its Character
  Body recreated in the new world, with its state carried across.
- The Framework's `JoltBackend` holds one `PhysicsSystem` per world today; it must route each body to its Reference
  Frame's system. Each backend also starts its own thread pool and 10 MB allocator, so they must share both before every
  Avatar in open space can have one.
- After each step in open space, Trillek adds the Avatar's motion and its Drift to its Space Position and puts the
  character back at its world's center, so Jolt never sees the Drift.
- Structures sit only in open space; there is no nesting.

Decided in the Moving Structures map, ticket _What a Reference Frame is in the ECS and in physics_
(`.scratch/moving-structures/issues/03-what-a-reference-frame-is.md`).
