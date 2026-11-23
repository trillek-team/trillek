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
`hub_ceiling` and `hub_ramp`, each a `.glb` and a `.png`. Running it again gives the same files, byte for byte.

- **The plate** is one whole tile of the hub, found by its object and material (`BLOCKS`), moved so its flat face is
  centered on and flush with the Cell's face. Its bevel goes down to a dark panel 2 cm below, which closes the block.
  The ramp lays one tile per Cell along its slope, stretched to the slope's length.
- **The other faces** are flat, in the color of the hub's `Back_panel`.
- **Colors** are `hub.mtl`'s converted from linear, as Blender writes them, to sRGB. The prior engine drew them
  unconverted, so the hub's flat colors look darker there (its ceiling brown rather than cream).
- **The atlas** holds the plate's texture, or its material's color when it has none, and the dark color in a strip on
  the right and bottom. The Framework draws a loaded mesh with the entity's `albedo` alone, so a block has one texture.
