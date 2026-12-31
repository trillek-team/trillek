# Porting assets from TEC

How to bring a TEC asset into `assets/` and prove it loads before a scene uses it. ADR 0002 sets the policy: convert
once, commit the result in its final form, keep no conversion script, and give the asset Trillek's names.

## Steps

1. **Convert** in your scratchpad, never in the repo. Python 3 with `numpy` and `pygltflib` in a venv covers glTF.
   Read TEC's loader for the format (`client/resources/` in [adam4813/tec](https://github.com/adam4813/tec)) and
   reproduce its math rather than trusting a third-party importer.
2. **Name** the output per ADR 0002: snake_case files, and materials and objects named for what they are, not
   Blender's `Material` or `Cube.001`. Keep the asset under `assets/models/` (or the matching folder for its type).
3. **Validate** each `.glb` with the Khronos validator until it reports 0 errors. Explain any warning you keep in the
   PR.
4. **Load it with the Framework's importer** and check the counts the ticket gives (meshes, materials,
   bones, animation frames, triangles).
5. **Look at it** with backface culling on: the Client for what the game will show, and Blender for a lit, spec-compliant
   second opinion on skinned models. Save the screenshots for the PR.

The step is done when the validator is clean, the importer loads the asset with the expected counts and no new warnings, and
the screenshots show it upright, textured, facing +Z (the Avatar body faces -Z, see below), and (if skinned) animating without twisted joints.

## Ported assets that needed no conversion

- **ROMs** (`assets/roms/type1.ffi`, `assets/roms/hello.ffi`): raw binary ROM images, at most 32 KiB, copied byte for
  byte from TEC's `assets/asm/` (the `tec-assets` submodule at `598cf7f`, "Add DCPU computer stand and sample asm
  files"; TEC at `fef5f94`). Their sources, `type1.asm` (TR3200) and `hello.asm` (DCPU-16N), stay in TEC.
  `.gitattributes` marks `*.ffi` binary so line-ending conversion never touches them.

## Converted assets

- **The Avatar body** (`assets/models/botplay.glb`): TEC's `assets/bot/botplay.obj` and `botplay.mtl` (the `tec-assets`
  submodule at `175983d`, last changed in `6b0f2b1`; TEC at `fef5f94`), exported once through Blender 4.5. One node and mesh, `botplay`, of 3112 triangles in five primitives,
  one per material. The OBJ's materials keep their diffuse colors as `baseColorFactor`, renamed for what they are
  (`Accent1` is `accent_orange`, `Accent2` `accent_red`, and `Base`, `Inside` and `Lens` lowercased), with
  `metallicFactor` 0. The bot is about 0.55 m across, centered on its origin. It is the one model that faces **-Z**,
  not +Z: it is drawn as the Avatar, whose forward and camera look down -Z, so its lens faces where the Player looks.
  The OBJ is Y-up with the lens on +X, so the export maps OBJ `(x, y, z)` to glTF `(z, y, -x)`. To do that in
  Blender, import with no axis conversion (`forward_axis="Y"`, `up_axis="Z"`), transform the mesh data so Blender
  holds `(z, x, y)`, and export Y-up. The validator reports 0 errors, 0 warnings.

- **The cube, the wedge and the Vidstand** (`assets/models/parts/cube.glb` and `wedge.glb`,
  `assets/models/vidstand/vidstand_body.glb` and `vidstand_screen.glb`): TEC's `.obj`s, written by `tools/obj-to-glb.py`,
  since the Framework draws only glTF models. They hold no material, so each prefab names its texture in `albedo`.

- **The hub's screens and computers** (`assets/models/parts/wide_screen.glb` and the rest): cut from the hub's decor
  by `tools/hub/export_blocks.py`, which moves each into its Part's frame (origin at its footprint's center, front
  at -Z) and folds its colors into one atlas, since the Framework draws a mesh with one texture. A screen's mesh is its
  own file with UVs the hub never had. `tools/hub/README.md` has the details.

## glTF constraints

The Framework reads glTF with its own importer; the comment at the top of `src/engine/assets/gltf_importer.hpp` in its
source lists what it supports, ignores with a warning, and refuses. What matters when converting:

- A file that needs Draco, meshopt or KTX2 fails to load. Embed textures as PNG or JPEG.
- One skin per file. A skinned node's own transform doesn't move its vertices, as glTF specifies, so bake it in.
- Morph targets, `TEXCOORD_1` and `KHR_texture_transform` are ignored.
- glTF's default `metallicFactor` is 1. Set `metallicFactor: 0` on anything that isn't metal.
- A part that needs its own texture (like the vidstand screen) is easier as its own file.

## Tooling recipes

All of this lives in the scratchpad. None of it is committed.

**Validator.** The npm package `gltf-validator` is a library, not a CLI:

```js
// validate.js: node validate.js <file.glb>...
const v = require('gltf-validator'), fs = require('fs'), path = require('path');
(async () => { for (const f of process.argv.slice(2)) {
  const r = await v.validateBytes(new Uint8Array(fs.readFileSync(f)), {uri: path.basename(f)});
  console.log(f, r.issues.numErrors, 'errors', r.issues.numWarnings, 'warnings');
  for (const m of r.issues.messages) console.log(' ', m.code, m.pointer || '', m.message);
}})();
```

`IMAGE_FEATURES_UNSUPPORTED` on a PNG usually means Photoshop colour chunks (`gAMA`, `cHRM`, `iCCP`). Dropping those
chunks when you embed the image clears it and leaves the pixels alone.

**Load check.** Call `engine::assets::ImportGltfModel(path)` and `ImportGltfClips(path)` (`engine/assets/gltf_importer.hpp`)
from a throwaway test: they need no world, window or GPU. Print the error, the `warnings`, and the counts of parts,
materials, joints and clips.

**Client screenshot.** Put the model in a level, run the Client and capture it with `tools/screenshot.ps1`
(`docs/guides/debugging-toolbelt.md`).

**Blender render.** With Blender 4.5 or later, run it headless with
`blender -b --factory-startup --python shots.py -- <out-dir>`. In the script:
- import with `bpy.ops.import_scene.gltf`;
- use the `BLENDER_WORKBENCH` engine, with `display.shading.color_type = "TEXTURE"` and `show_backface_culling =
  True`;
- step frames with `scene.frame_set`.

The importer maps glTF +Z (the model's front) to Blender -Y, so put the front camera on -Y.
