# The hub

Every new world starts inside the hub, a three-level station of about 40 × 18 × 79 m. It isn't a fixed set piece: it
is one Structure, made of Parts, that Players stand in and change like anything they build. Terms are in
[`GLOSSARY.md`](../../GLOSSARY.md) (Seed, Hub block, Lamp, Railing, Build platform, Door).

## How it plays

### The Seed

- A Server with no Save of its own loads the Seed (`assets/seeds/`), a save document holding the hub, the same way it
  loads a Save. Offline, Hosting and the Dedicated Server all start from it.
- The Seed is never written. From the first autosave on, the world, hub included, is the Server's own Save, and a
  Player's changes to the hub last. An existing Save is loaded as it is, and the hub never reappears over it.
- A Seed that won't load stops the Game, like a bad Save (amends
  [ADR 0009](../adr/0009-the-save-is-a-level-independent-snapshot.md)).
- Changing the Seed changes only new worlds.

### What the hub is made of

- **The shell** (floors, walls, ceilings and the ramps between floors) is about 4,500 hub blocks on the hub's own
  1 m grid. A hub block is solid, with the hub's tile on one face and a dark panel on the others, so a wall shows its
  finished side inward and rooms keep their full size. The LVL0 room sits 1 m below the main deck, joined to it by
  rows of `hub_ramp`s.
- **The Root Part** is visible at the center of the LVL0 room floor, so a Player can see why one block stays until
  last.
- **Screens, Computers and consoles** from the hub's art are Part types, so they work like any Player's: a 6 × 2 m
  wide Screen over the balcony is wired to a Computer in the wall, and the supercomputer stands in the basement.
- **Lamps** light the hub, placed from the art's light fixtures, each with its back on the shell, and its top too
  where the shell has a corner.
- **Doors**: a closed Door fills each of the hub's 14 door openings, in its three sizes (2×3, 4×3, 6×4).
- **Airlocks**: the hub's three ways out, the west and east ends of the south wing's cross corridor and the south
  corridor's end, are Airlocks of one shape: two closed octagonal Doors (`door_3x3`) with a 4 Cell chamber between
  them.
  - West and east use the cross corridor's last Cells: the outer Door is in the corridor's opening and the inner one
    5 Cells in. South is a 3-wide tube of hub blocks out of a wall that closes the corridor's 6 × 5 end: the inner
    Door is in that wall, at the level of the corridor's raised walk, which now runs up to it, and the outer Door is
    5 Cells out.
  - Four Buttons sit 2 m up on the passage's side wall toward the hub's middle (z = 36 for west and east, the tube's
    x = -1 wall for south): outside the outer Door on the wall's end face, above the walkway's railing, and beside
    each Door on its chamber side and the inner Door's hub side.
  - By the inner Door on the hub side stand a Computer, in the wall at floor level, and a Drive holding the `airlock`
    Disk on the floor against it, under the hub-side Button. West and east use the corridor's side wall; south uses
    the wall across the corridor's end, so its hub-side Button is on that wall too.
  - Two Lamps light each chamber from the ceiling corner across from the Buttons.
  - The Computer's Wires carry the Slots the airlock program expects: the Drive 0, the outer Door 1, the inner Door 2,
    then the Buttons 3 to 6 from outside in. A Player presses a Button to cycle through; the Doors, Run by the
    Computer, can't be Used, so every way out of the hub is closed until a Player presses one. The hub's other Doors
    are unwired and work as before.
- **Build platforms**: outside each Airlock's outer Door, a 14 m walkway runs out level with the Airlock's floor, as
  wide as its wall frame and railed on both edges. Two rows of `hub_ramp`s then take it 2 m down onto a 50 x 50 m
  floor centered on it. The floor is railed all around except where the ramps come in. Each platform railing has a
  Lamp every 4 m, as the walkways do. The south walkway starts past the tube, at z = 47, and its platform spans z = 61 to
  110, 2 m below the south corridor's raised walk. The platforms stand 4 m apart and clear of the hub.
  Together they are most of the Seed's Parts, about 8,000 of its 13,700.
- **Spawn Points** are on the main deck beside the LVL0 room, facing it. Bob, the hub's NPC, stands in the room.
- Players build with the same hub blocks from the hotbar's second page.

### How it is made

The hub is generated from the art (`hub.obj`, kept out of git) by checked-in Python tools under `tools/hub/`, whose
output is committed so the build never runs Python. `plan_airlocks.py` writes the Airlocks' Parts, Wires and the
Drives' Part states. The generator prints a report of every Part it placed and
dropped. Decor that isn't yet a Part type (pipes, sleeping cells and the rest) is exported as meshes in the hub's frame
and placed nowhere yet. The balcony railing is decor too, but the build platforms' Railings are cut from its level
middle.

## Open

- [Improved lighting](../../.scratch/backlog/issues/15-improved-lighting.md): what's left is Framework work.
- [Seeded solar system generation](../../.scratch/backlog/issues/36-seeded-solar-system-generation.md): the brief's
  world from a seed. The hub's Seed is a save document, not that seed.
