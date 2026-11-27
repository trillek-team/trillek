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
- **Lamps** light the hub, placed from the art's light fixtures.
- **Doors**: a closed Door fills each of the hub's 14 door openings, in its three sizes (2×3, 4×3, 6×4).
- **Build platforms**: outside each of the south wing's three airlocks (the cross corridor's two ends and the south
  corridor's end), a 14 m walkway runs out level with the airlock's floor, as wide as its wall frame and railed on
  both edges. Two rows of `hub_ramp`s then take it 2 m down onto a 50 x 50 m floor centered on it. The floor is
  railed all around except where the ramps come in. The south corridor's raised walk ends 1 m above its airlock's
  floor, and a row of ramps takes that step. Each platform railing has a Lamp every 4 m, as the walkways do. The
  platforms stand 4 m apart and clear of the hub. Together they are most of the Seed's Parts, about 8,000 of its
  13,700.
- **Spawn Points** are on the main deck beside the LVL0 room, facing it. Bob, the hub's NPC, stands in the room.
- Players build with the same hub blocks from the hotbar's second page.

### How it is made

The hub is generated from the art (`hub.obj`, kept out of git) by checked-in Python tools under `tools/hub/`, whose
output is committed so the build never runs Python. The generator prints a report of every Part it placed and
dropped. Decor that isn't yet a Part type (pipes, sleeping cells and the rest) is exported as meshes in the hub's frame
and placed nowhere yet. The balcony railing is decor too, but the build platforms' Railings are cut from its level
middle.

## Open

- [Airlocks](../../.scratch/backlog/issues/47-airlocks.md): the art's three airlocks aren't Doors and have no Part
  type.
- [Door art with a frame and a separate panel](../../.scratch/backlog/issues/46-door-art.md)
- [Improved lighting](../../.scratch/backlog/issues/15-improved-lighting.md): what's left is Framework work.
- [Seeded solar system generation](../../.scratch/backlog/issues/36-seeded-solar-system-generation.md): the brief's
  world from a seed. The hub's Seed is a save document, not that seed.
