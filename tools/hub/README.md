# Hub tools

Tools that turn the hub's art into Parts. Their output is committed, so a build never runs them.

## What they need

- Python 3 with Pillow (`pip install pillow`; last run with 12.1.1, whose PNG compression the committed atlases match).
- The hub's art in `assets/models/hub/`: `hub.obj`, `hub.mtl` and `textures/`. It is not committed, so get it from
  whoever has it before running anything here.

`hub.obj` is laid out in meters on a 1 m grid whose edges are at x = k + 0.5, z = k + 0.3 and y = k + 0.5, to within
about 1 cm.

## `export_blocks.py`

    python tools/hub/export_blocks.py

Writes a mesh and an atlas for each hub block to `assets/models/parts/`: `hub_floor`, `hub_floor_marked`, `hub_wall`,
`hub_ceiling` and `hub_ramp`, each a `.glb` and a `.png`. It also writes the hub's decor to
`assets/models/props/` (below). Running it again gives the same files, byte for byte.

- **The plate** is one whole tile of the hub, found by its object and material (`BLOCKS`), moved so its flat face is
  centered on and flush with the Cell's face. Its bevel goes down to a dark panel 2 cm below, which closes the block.
  The ramp lays one tile per Cell along its slope, stretched to the slope's length.
- **The other faces** are flat, in the color of the hub's `Back_panel`.
- **Colors** are `hub.mtl`'s converted from linear, as Blender writes them, to sRGB. The prior engine drew them
  unconverted, so the hub's flat colors look darker there (its ceiling brown rather than cream).
- **The atlas** holds the plate's texture, or its material's color when it has none, and the dark color in a strip on
  the right and bottom. The Framework draws a loaded mesh with the entity's `albedo` alone, so a block has one texture.

**Decor** is every hub object not in `SHELL` (the same list `plan_hub.py` reads; keep the two in step): the consoles and
their controls, screens, computer body, supercomputer, sleeping cells, mounted table, pipes, wires and cables, doors,
railings, airlocks, docking and the window frames. Each becomes `props/<name>.glb`,
named for its hub object with Blender's `_Cube.NNN` suffix dropped and snake_case (`consolecontrols.glb`,
`wires_pipes_and_cables.glb`; 21 files).

- **In the hub's frame**, not recentered, so placing one later needs no stored offsets.
- **Materials carry over**: one primitive per material, with the MTL's color as `baseColorFactor` or, for the one
  textured decor material (the computer's keyboard), its texture embedded. There is no atlas, since nothing draws them.
- **Nothing uses them yet**: no Part prefab, and nothing places them. A rerun removes a `props/` file whose object is
  gone.

## `plan_hub.py`

    python tools/hub/plan_hub.py

Turns the hub's shell into Parts and writes `hub_build.json`, the recording `build_hub.js` replays: where to stand, and
each Part to place from there. It reads the Part types' footprints and Connection Points from their prefabs and the
Avatar's reach from its own, so rerun it when the grid, the blocks or the reach change, then build again. The same input
gives the same file. It prints how many Parts of each type, and every plate and Part it left out with why.

- **Plates** are the shell's 1 m tiles, read by object (`SHELL`) and material (`BLOCK_OF`). Which way a plate faces makes
  it a floor, ceiling or wall, and its block fills the Cell behind it. The 45 degree chamfers are skipped.
- **Off the grid.** Floors and ceilings half a Cell off snap away from the main deck, so no level loses height: the LVL0
  room, Lvl-1 and Ceiling2 down, the upper deck and the stair landings up. The hall's walls snap back, out of the hall.
  The sleeping room snaps toward the corridor it opens on.
- **Two plates for one Cell**: a floor wins over a ceiling, and a ceiling over a wall. A partition with a panel on both
  sides is one block on its +x or +z side.
- **Corners.** A wall's block meets its room's floor and ceiling only edge to edge, where nothing joins, so a wall block
  goes in the corner under and over it.
- **Ramps** go on the LVL0 room's four rims (`RIMS`), and the Root Part in the middle of its floor. Parts that don't
  connect to it are dropped.

## `build_hub.js`

    node tools/hub/build_hub.js [--watch] [--minutes <n>] [--config Release|Debug]

Replays `hub_build.json` in a running game and writes the result to `assets/seeds/hub.json`, the shipped Seed. It needs
a build of both Games, but not the hub's art. The same recording gives the same Seed, byte for byte.

It starts a Client on an empty world with gravity off for its Avatar, moves the Avatar from stand to stand, and places
every Part with a `PlacePart` Command over the Flecs REST API, so the Server's own rules accept each one. Then it takes
the Structure from the game's save. As fast as it goes, that is about six minutes.

**To watch or film it**, `--watch --minutes 20` builds on a Dedicated Server over twenty minutes, with a second Client
for you. Your Avatar has no gravity either: walk where you look, and it climbs or dives. Frame the shot, then press Enter
in the terminal to start. A Part your Avatar is in the way of is refused and sent again every two seconds. Press Enter
again at the end; only then do the games close.
