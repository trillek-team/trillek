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
`hub_ceiling` and `hub_ramp`, each a `.glb` and a `.png`. It also writes the lamp there: the first of the maintenance
corridor's wall lights, a `Lights` tube about 1.94 m long in a `Plastic` housing, pressed to 1 m along X with the
housing's flat back on the Cell's +Z face and its flat top on the Cell's top. `lamp.glb` is the tube, which the prefab
draws unlit, and `lamp_housing.glb` the housing, a lit child, each in its material's color. And it writes the hub's decor to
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
railings (the balcony's, which `export_railings.py` also cuts the Railing Part types from), airlocks, docking and the
window frames. Each becomes `props/<name>.glb`,
named for its hub object with Blender's `_Cube.NNN` suffix dropped and snake_case (`consolecontrols.glb`,
`wires_pipes_and_cables.glb`).

- **In the hub's frame**, not recentered, so placing one later needs no stored offsets.
- **Materials carry over**: one primitive per material, with the MTL's color as `baseColorFactor` or, for the one
  textured decor material (the computer's keyboard), its texture embedded. There is no atlas, since nothing draws them.
- **Most are unused**: no Part prefab, and nothing places them. A rerun removes a `props/` file whose object is gone.

**Decor Parts** are the decor objects in `PART_DECOR` that are Part types too: `wide_screen` (`screen2`), `small_screen`
(`screen1`), `tiny_screen` (`screen4_body`), `computer_small` (`computer_body`), `console`, `console_controls`
(`consolecontrols`) and `supercomputer`. They go to `assets/models/parts/` instead, and a rerun removes their `props/`
file.

- **In the Part's frame**: turned about +Y so the front (where the screen or controls face) is -Z, then moved so the
  mesh sits in its footprint as `align` says on each axis, centered or flush with a side. The Part's origin is its
  footprint's center. The printed collider offset and half extents are the mesh's box, which the prefab copies.
- **A screen** is the object's `screen` material, written as its own mesh (`<part>_screen.glb`, or `<part>.glb` when
  the object has nothing else) with UVs laid over its largest face, since the hub gives it none. Its face (center, normal, size) goes in the prefab's `screen`, for Focus to frame. `computer_small` and `console` have only a bezel
  in their own `screen` material, so their Screen is the flat display next to it (`screen4_body`, `screen1`; `display`). A Part's Screen shows
  its Computer's output through them.
- **The body** is everything else, in one primitive: each flat color a swatch in a row of `<part>.png`, and the
  keyboard's texture in its top left quarter. Like a block, a body has one texture.
- **The `supercomputer`** is the hub's size, 20 x 5 x 20 Cells.
- **Their prefabs** (`assets/prefabs/parts/`) are written by hand from the printed numbers. A Screen Part is plain, a
  Computer Part holds a Computer, `computer_small` is a Computer and Screen wired as the Vidstand is, and
  `console_controls` is a Keyboard.

## `export_doors.py`

    python tools/hub/export_doors.py

Writes the hub's Doors to `assets/models/parts/`: `door_2x3`, `door_4x3` and `door_6x4`, each a frame (`.glb` and
`.png`) and two panels (`<door>_panel_left.glb` and `<door>_panel_right.glb`). It reads `Doors_Cube.042` and reuses
`export_blocks.py`'s Part export, so the units, axes, swatch atlas and byte-for-byte reruns are the same.

- **One frame per size**: the first frame of the object that is 2 x 3, 4 x 3 or 6 x 4 m and 0.5 m deep. The thin ones
  (0.25 m) and the sleeping room's reuse their size's mesh.
- **The leaves** are drawn open in the art, slid into the jambs and fused to the frame, so only a band of each shows:
  the light one (`Front_panel`) at one jamb and the dark one (`Plastic`) at the other. The frame's mesh leaves them out,
  and each becomes a panel modeled closed from its band: from just inside the frame's side to the middle, where the two
  meet. Their meeting edge is upright to where the opening's top corners are cut, then leans as the light band's edge
  does, so it shows the art's lean. Each panel's open offset slides it back to where its band is.
- **In the Part's frame**: turned so the width runs along x and the depth along z, and centered on its footprint, which
  is the Door's own, 1 Cell deep. The prefabs' colliders are written by hand from the footprint, not from the mesh. Each
  prints its panels' colors and open offsets, which the prefab's `material` and `door_panel` copy, and the hub box it
  came from.

`door_3x3`, the airlock's octagonal Door, is cut from `Airlock1_Cube.052`: the frame is its octagonal rim, which the
art sets in the hub's wall, with the four corners out to the 3 x 3 m square filled in the rim's `Plastic`, as deep as
the rim, so the frame closes a square hole, and its one leaf, drawn closed (a shallow pyramid over a flat back), is rebuilt as a convex solid from the
art's rings and split at x = 0 into `door_3x3_panel_left.glb` and `door_3x3_panel_right.glb`, each capped at the cut. Both
panels take the leaf's color and open offsets of +-1.45 m, which clear the hole. The prefab's open collider is a 1 m box
over each of the plate's four corners, written by hand.

## `export_button.py`

    python tools/hub/export_button.py

Writes the Button's plate, `button.glb`, to `assets/models/parts/`: a box 0.4 m square and 4 cm thick, centered on the
Cell's back face (+Z) with its back flush against it. It reads none of the hub's art, so it needs nothing above. The mesh
carries no color: the prefab draws it light green.

## `export_railings.py`

    python tools/hub/export_railings.py

Writes the Railings to `assets/models/parts/`: `railing_1`, `railing_5` and `railing_corner`, each a `.glb` and a
`.png`. It cuts them from `Railing2_Cube.029`, the balcony's railing, and reuses `export_blocks.py`'s Part export, so the
units, axes, swatch atlas and byte-for-byte reruns are the same.

- **The straight ones** are 1 and 5 Cells of the level middle of the railing's north side. Their pieces break at every
  Cell edge and at each post, so the cut crosses no triangle. It stops if one would.
- **In the Part's frame**: the run along x, centered in its Cells, and pressed from 1.25 m to 1 m high so it fills
  its Cells and a Lamp on top fills the one above. The posts' braces lean toward +Z, the drop.
- **The corner** is two arms of the 1 m railing, each clipped just past its post with the cut ends closed. The arms
  run to -x and -z, with the braces leaning to +x and +z. The art's own corners are on its sloped runs. The railing is
  one-handed, so both arms are its -x half, one turned.
- **Their prefabs** are written from the printed numbers: a thin box collider for the straight ones, and the corner's
  own mesh as its collider.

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

## `plan_stairs.py`

    python tools/hub/plan_stairs.py

Writes `stairs.json`: the wedge flights, and the `hub_wall` blocks under them, that take each of the two stairwells
from the basement floor to the doorway at the balcony's level. The shell has the shafts and their landings but no
steps, since the hub's own are 45 degree chamfers (see `plan_hub.py`). Each shaft is four Cells across, with a landing at
y = -2 and y = 4 at its far end, the deck's floor at y = 1 and a doorway floor at y = 6. The shaft's floor is at
y = -6, level with the supercomputer's floor, and `plan_stairs.py` lays it and the first landing there itself, after
`decor.json`'s `remove_boxes` clear the shell's higher ones. Four flights, one lane of the
shaft each, run between them (the docstring has the list), each Cell a `wedge` rising 1 m. The east shaft is the west
one mirrored about x = 0.5. It reads the Seed and stops if a Part would land in a filled Cell, and leaves a block the
Seed already has (the deck's floor) as it is. `build_hub.js` puts the result in the Seed.

## `plan_lights.py`

    python tools/hub/plan_lights.py

Writes `lights.json`: a `lamp` Part for each spot of the hub that wants a light. `hub.obj` has 611 light fixtures (faces
of its `Lights` material, joined where they share a vertex), more than a Seed should light, so the script keeps a
fixture only when none already kept is within 2 m, the biggest first. Each kept fixture's lamp goes in the empty Cell
nearest it that touches a Part of the shell and is outside every Door's Cells (`decor.json`'s and `airlocks.json`'s) and every Airlock's chamber, so it joins the Structure; a fixture with no such Cell within 1.6 Cells
(the docking bay, past the shell) is skipped. The Airlocks' own blocks (the south tube) don't count as shell, since an
Airlock lights itself and the tube reaches out toward the docking bay. The lamp's orientation sets its back against the shell, and its top too
where the shell has a corner (a wall under a ceiling), else upright, then its back toward the fixture and its length
along the fixture's. It reads the Seed with its lamps left out, and the build platforms' Parts as Cells a lamp can't take but not as
shell, so the same hub gives the same file. A lamp is one point light, so nearby lamps' light overlaps rather than one big light washing out a room.

## `plan_airlocks.py`

    python tools/hub/plan_airlocks.py

Writes `airlocks.json`: the Parts of the hub's Airlocks (`AIRLOCKS`), the Wires that join each one's Devices to its
Computer, each with its Slot, and each Drive's Part state naming the `airlock` Disk. The west and east Airlocks are the
cross corridor's last Cells, which are walled and ceiled already, and the south one is a tube of its own (below):

- **Two `door_3x3`s**, the outer one in the opening's Cell (x = -14 and 15) and the inner one 5 Cells in (x = -9 and
  10), so the 4 Cells between are the chamber.
- **Four Buttons** on the side wall toward the hub's middle (z = 36), 2 Cells above the floor, each in the lane Cell
  beside its Door: outside the outer Door (on the side wall's end face, above the walkway's railing), the chamber side
  of the outer Door, the chamber side of the inner Door, and the hub side of the inner Door. Each Button's back is
  against the wall.
- **A `computer`** in place of the side wall's floor-level `hub_wall` by the inner Door on the hub side, and **a
  `drive`** on the floor against it, under the hub-side Button.
- **The Slots** the airlock program expects: the Drive 0, the outer Door 1, the inner Door 2, then the Buttons in the
  order above, 3 to 6.
- **Two `lamp`s** in the chamber, one at each end in the ceiling corner across from the Buttons. `airlocks.json` lists
  each chamber's Cells (`chambers`), and `plan_lights.py` puts no lamp of its own there.

**The south Airlock** is the same shape out of the south corridor's end (z = 41), a 6 x 5 opening above the corridor's
raised walk. A `tube` Airlock is walled, floored and ceiled with `hub_wall`s from the chamber's first Cell to the outer
Door's, 3 lanes wide (x = 0 to 2, the chamber z = 42 to 45, the outer Door at z = 46). Its `end_wall` of `hub_wall`s
fills the rest of the opening around the inner Door, and its `raised_walk` of `hub_floor_marked` runs the corridor's
raised walk up to that wall, where `plan_platforms.py` used to step it down. Its Buttons are on the tube's x = -1 wall,
and its Computer, Drive and hub-side Button against the end wall rather than the side wall, since the corridor beyond
it is wider than the tube.

It reads the Seed and stops if a Part would land in a filled Cell, but for the `hub_wall` a Computer replaces, and
leaves out its own last plan and what is planned after it (lamps and the build platforms), so the same Seed gives the
same file. `build_hub.js` puts the result in the Seed, `plan_platforms.py` reads the south Airlock's end from it, and
`plan_lights.py` keeps lamps out of its Doors' and chambers' Cells. After a change here, each step reading what the one
before wrote into the Seed:

    python tools/hub/plan_airlocks.py && node tools/hub/build_hub.js --decor
    python tools/hub/plan_platforms.py && node tools/hub/build_hub.js --decor
    python tools/hub/plan_lights.py && node tools/hub/build_hub.js --decor

## `plan_platforms.py`

    python tools/hub/plan_platforms.py

Writes `platforms.json`: the three build platforms outside the hub's Airlocks. Those are the cross corridor's outer
Doors at x = -14 and x = 15, and the south Airlock's at the end of its tube, toward the art's third airlock past the
unbuilt docking bay, which it reads from the Seed (the `door_3x3` furthest along +z). From each it lays a 14 Cell
walkway of `hub_floor`, level with the Airlock's floor and as wide as its wall frame, with Railings along both edges. It then puts a `hub_ramp` a Cell down in every lane, twice, the higher
one on blocks, at the near edge of a 50 x 50 floor centered on the walkway. A ring of Railings goes around the floor,
`railing_5`s with `railing_1`s for what's left and a `railing_corner` at each corner, broken only where the ramps come
in. Every 4 Cells along a Railing, a Lamp lies on the floor inside it, its back to the Railing, in the corner
between the two, but at the floor's corners and where a ramp is in the way. Each Railing's braces lean out over the drop. The sizes are constants at
the top of the script. It reads the Seed and stops if a Part would land in a filled Cell, and leaves out its own last
plan, so the same Seed gives the same file.

## `build_hub.js`

    node tools/hub/build_hub.js [--watch] [--minutes <n>] [--config Release|Debug]
    node tools/hub/build_hub.js --decor

Replays `hub_build.json` in a running game and writes the result to `assets/seeds/hub.json`, the shipped Seed. It needs
a build of both Games, but not the hub's art. The same recording gives the same Seed, byte for byte.

It starts a Client on an empty world with gravity off for its Avatar, moves the Avatar from stand to stand, and places
every Part with a `PlacePart` Command over the Flecs REST API, so the Server's own rules accept each one. Then it takes
the Structure from the game's save. As fast as it goes, that is about six minutes.

**`decor.json`** is what goes in the Seed besides the shell: a `hub_floor` under the supercomputer (`fill_boxes`, one type in every Cell of a box), since the model has no floor of its own, the Structure's `origin_y`, which stands its lowest Cell on the ground (the stairwells reach one below the shell's), the shell Parts it takes out (`remove`, by Cell), the Parts
it puts in after the shell (`parts`) and the Seed's Wires (`wires`, pairs of anchor Cells). `lights.json`'s lamps and `platforms.json`'s Parts go in with it, and every `lamp` already in the Seed comes out first. Today that is a `wide_screen`
hung 6 x 2 m under the upper balcony's edge, a `computer` in the wall behind it and a `keyboard` against the wall on the balcony floor, wired together, and the hub's 14 Doors (`door_2x3`, `door_4x3`, `door_6x4`, each in its wall's hole, oriented 0 or 1 so its way through crosses the wall), with `hub_wall` in the x = 7 hole above and below its Door, and in the far-west and sleeping rooms' walls above, below
and beside theirs, where the art's door frames stood, as `fill_boxes`. The build
applies it, with `stairs.json`, when it writes the Seed. `remove_boxes` takes out every shell Part in a box of Cells, which
is how the `supercomputer` replaces the basement hall's floor: it fills the hall, x -9 to 10, y -5 to -1, z -9 to 10. `--decor` applies it with no game, to the shell the recording places (what a build's save
holds) under the Seed's pose, which is all a change to `decor.json` or a plan needs; a Part a plan no longer has
goes, and applying it twice changes nothing.

**`airlocks.json`**'s Parts go in the same way, its Wires, each with its Slot, join `decor.json`'s, and its Part states
are the Seed's `part_states`, the only ones it has.

**To watch or film it**, `--watch --minutes 20` builds on a Dedicated Server over twenty minutes, with a second Client
for you. Your Avatar has no gravity either: walk where you look, and it climbs or dives. Frame the shot, then press Enter
in the terminal to start. A Part your Avatar is in the way of is refused and sent again every two seconds. Press Enter
again at the end; only then do the games close.
