"""Cuts the hub blocks out of the hub's art: one .glb mesh and one .png atlas per hub Part type, and one .glb per decor
object, kept for later.

    python tools/hub/export_blocks.py

See README.md beside this file for what it needs and writes.
"""

import json
import math
import re
import struct
from dataclasses import dataclass
from pathlib import Path

from PIL import Image

REPO = Path(__file__).resolve().parents[2]
HUB = REPO / "assets" / "models" / "hub"
OUT = REPO / "assets" / "models" / "parts"
PROPS = REPO / "assets" / "models" / "props"

# The hub's shell: every other object is decor. Keep in step with SHELL in plan_hub.py.
SHELL = {
    "FloorLVL0_Cube.030",
    "FloorLvl-1_Cube.001",
    "FloorLvl1Cafeteria_Cube.005",
    "FloorLvl1Main_Cube.022",
    "FloorLvl1MaintenenceRoom_Cube.048",
    "FloorLvl1SleepingRoom_Cube.024",
    "FloorLvl1StorageArea_Cube.004",
    "Inside_Structure_Cube.025",
    "Ceiling_Cube.019",
    "Ceiling2_Cube.003",
    "StaircaseCeiling_Cube.010",
    "StorageAreaCeiling_Cube.007",
    "MainWalls_Cube.021",
    "MainWalls.001_Cube.006",
    "MainteneceCorridor_Cube.047",
    "SleepingRoom_Cube.014",
    "SleepingRoomCorridor_Cube.031",
    "Staircase_Cube.043",
}
# raylib reads 16-bit indices, so a primitive stays well under 65536 vertices.
MAX_PRIMITIVE_TRIANGLES = 20000
# How far a block's hidden dark face under its plate is sunk below where the plate's bevel meets the box: far enough
# that the depth buffer keeps it behind the plate from across the build platforms.
SUNK_DEPTH = 0.2

ATLAS_SIZE = 512
# The plate fills the atlas's top left, wrapped PLATE_MARGIN texels past its edges so filtering never reaches the dark.
PLATE_SIZE = 448
PLATE_MARGIN = 16
# Every dark face samples one point in the middle of the dark strip the plate leaves on the atlas's right and bottom.
DARK_UV = ((ATLAS_SIZE + PLATE_SIZE + 2 * PLATE_MARGIN) / 2 / ATLAS_SIZE,) * 2
DARK_MATERIAL = "Back_panel"

# How far apart two depths in the same tile's face may be, in meters.
EPSILON = 1e-3


@dataclass(frozen=True)
class Block:
    """One hub Part type: the hub object and material its tile is cut from, the way the plate faces (the same in the
    hub and on the Part), and the plate's right and up as seen from outside. `ramp` lays the tile along a 1 m rise
    over 2 m instead of on a cube's face."""

    name: str
    hub_object: str
    material: str
    out: tuple
    right: tuple
    up: tuple
    ramp: bool = False


BLOCKS = [
    Block("hub_floor", "FloorLvl1Cafeteria_Cube.005", "GroundPanel2", (0, 1, 0), (1, 0, 0), (0, 0, -1)),
    Block("hub_floor_marked", "FloorLvl1StorageArea_Cube.004", "GroundPanel2Blue", (0, 1, 0), (1, 0, 0), (0, 0, -1)),
    Block("hub_wall", "MainWalls.001_Cube.006", "Front_panel", (0, 0, -1), (-1, 0, 0), (0, 1, 0)),
    Block("hub_ceiling", "StorageAreaCeiling_Cube.007", "CreamyPaint", (0, -1, 0), (1, 0, 0), (0, 0, 1)),
    Block("hub_ramp", "FloorLvl1Cafeteria_Cube.005", "GroundPanel2", (0, 1, 0), (1, 0, 0), (0, 0, -1), ramp=True),
]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def scaled(a, k):
    return tuple(x * k for x in a)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def normalized(a):
    return scaled(a, 1 / math.sqrt(dot(a, a)))


# Reading hub.obj and hub.mtl


def read_triangles(path, wanted):
    """Every vertex position, and the triangles of each wanted (object, material) as vertex indices."""
    positions, triangles = [], {key: [] for key in wanted}
    current_object = current = None
    with open(path, encoding="utf-8") as obj:
        for line in obj:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == "v":
                positions.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "o":
                current_object, current = fields[1], None
            elif fields[0] == "usemtl":
                current = triangles.get((current_object, fields[1]))
            elif fields[0] == "f" and current is not None:
                corners = [int(corner.split("/")[0]) - 1 for corner in fields[1:]]
                current.extend((corners[0], corners[i], corners[i + 1]) for i in range(1, len(corners) - 1))
    return positions, triangles


def read_materials(path):
    """Each material's diffuse color and, when it has one, its texture's path."""
    materials, current = {}, None
    with open(path, encoding="utf-8") as mtl:
        for line in mtl:
            fields = line.split(maxsplit=1)
            if not fields:
                continue
            if fields[0] == "newmtl":
                current = materials.setdefault(fields[1].strip(), {"texture": None})
            elif fields[0] == "Kd":
                current["color"] = tuple(float(v) for v in fields[1].split())
            elif fields[0] == "map_Kd":
                current["texture"] = path.parent / fields[1].strip().replace("\\", "/")
    return materials


def connected_tiles(triangles):
    """The triangles grouped into pieces that share no vertex, in file order."""
    parent = {}

    def root(vertex):
        while parent.setdefault(vertex, vertex) != vertex:
            vertex = parent[vertex]
        return vertex

    for a, b, c in triangles:
        parent[root(b)] = root(a)
        parent[root(c)] = root(a)
    tiles = {}
    for triangle in triangles:
        tiles.setdefault(root(triangle[0]), []).append(triangle)
    return list(tiles.values())


# Cutting a tile


def cut_plate(block, positions, triangles):
    """The first whole tile of `block` that faces its `out` in the hub, as outward triangles in the plate's own frame
    (right, up, depth), centered on the Cell's face with its flat face at depth 0 and its bevel below; and its
    thickness."""
    for tile in connected_tiles(triangles):
        frame = {}
        for vertex in {v for triangle in tile for v in triangle}:
            position = positions[vertex]
            frame[vertex] = (dot(position, block.right), dot(position, block.up), dot(position, block.out))
        low = [min(p[axis] for p in frame.values()) for axis in range(3)]
        high = [max(p[axis] for p in frame.values()) for axis in range(3)]
        width, height, thickness = sub(high, low)
        if not (0.9 < width < 1 and 0.9 < height < 1 and 0 < thickness < 0.1):
            continue
        # The bevel makes the flat face narrower than the base, so the tile faces `out` only with the narrow end out.
        if max(p[0] for p in frame.values() if high[2] - p[2] < EPSILON) > high[0] - EPSILON:
            continue
        center = ((low[0] + high[0]) / 2, (low[1] + high[1]) / 2, high[2])
        plate = []
        for triangle in tile:
            corners = [sub(frame[vertex], center) for vertex in triangle]
            if all(corner[2] < EPSILON - thickness for corner in corners):
                # The tile's underside, hidden against the dark panel.
                continue
            # The hub's windings and normals disagree in places, and a plate is only seen from outside.
            faces_out = cross(sub(corners[1], corners[0]), sub(corners[2], corners[0]))[2] > 0
            plate.append(corners if faces_out else corners[::-1])
        return plate, thickness
    raise SystemExit(f"hub.obj has no whole tile for {block.name} ({block.hub_object}, {block.material})")


# Building a block's mesh: a list of (corners, uvs) triangles, in the Part's own frame


def placed_plate(plate, place):
    """The plate's triangles moved by `place`, the atlas's plate covering the tile's outline as a hub texture does."""
    # The tile is centered, so each half extent is its largest coordinate.
    half = [max(corner[axis] for triangle in plate for corner in triangle) for axis in range(2)]

    def uv(corner):
        x = PLATE_MARGIN + (corner[0] / half[0] + 1) / 2 * PLATE_SIZE
        y = PLATE_MARGIN + (1 - corner[1] / half[1]) / 2 * PLATE_SIZE
        return (x / ATLAS_SIZE, y / ATLAS_SIZE)

    return [([place(corner) for corner in triangle], [uv(corner) for corner in triangle]) for triangle in plate]


def above_floor(triangles):
    """The parts of `triangles` inside the Cell, cut off at its bottom."""
    kept = []
    for corners, uvs in triangles:
        polygon = []
        for (a, a_uv), (b, b_uv) in zip(zip(corners, uvs), zip(corners[1:] + corners[:1], uvs[1:] + uvs[:1])):
            if a[1] >= -0.5:
                polygon.append((a, a_uv))
            if (a[1] >= -0.5) != (b[1] >= -0.5):
                t = (-0.5 - a[1]) / (b[1] - a[1])
                polygon.append((add(a, scaled(sub(b, a), t)), add(a_uv, scaled(sub(b_uv, a_uv), t))))
        for i in range(1, len(polygon) - 1):
            fan = [polygon[0], polygon[i], polygon[i + 1]]
            kept.append(([corner for corner, _ in fan], [uv for _, uv in fan]))
    return kept


def dark_polygon(corners, inside):
    """A flat convex polygon in the dark color, wound to face away from the point `inside`."""
    normal = cross(sub(corners[1], corners[0]), sub(corners[2], corners[0]))
    if dot(normal, sub(corners[0], inside)) < 0:
        corners = corners[::-1]
    return [([corners[0], corners[i], corners[i + 1]], [DARK_UV] * 3) for i in range(1, len(corners) - 1)]


def dark_box(low, high, sunk_face=None):
    """A box in the dark color. The face toward `sunk_face` (an outward direction along an axis), if given, is sunk
    SUNK_DEPTH into the box, the sides still reaching the box's edge."""
    inside = scaled(add(low, high), 0.5)
    triangles = []
    for axis in range(3):
        u, v = (axis + 1) % 3, (axis + 2) % 3
        for end in (low, high):
            side = 1 if end is high else -1
            at = end[axis] - (side * SUNK_DEPTH if sunk_face and sunk_face[axis] == side else 0.0)
            corners = []
            for at_u, at_v in ((low, low), (high, low), (high, high), (low, high)):
                corner = [0.0, 0.0, 0.0]
                corner[axis], corner[u], corner[v] = at, at_u[u], at_v[v]
                corners.append(tuple(corner))
            triangles += dark_polygon(corners, inside)
    return triangles


def cube_mesh(block, plate, thickness):
    """A 1 m cube: the plate flush with its `out` face, its bevel down to a dark box, and the other five faces dark.
    The box's face under the plate is sunk: only `thickness` behind the plate's, it z-fights with it from far off, a
    whole block at a time. It stays, sunk, since it is what shows dark through the seams between plates."""

    def place(corner):
        x, y, depth = corner
        return add(add(scaled(block.right, x), scaled(block.up, y)), scaled(block.out, 0.5 + depth))

    low = tuple(-0.5 + (thickness if axis < 0 else 0) for axis in block.out)
    high = tuple(0.5 - (thickness if axis > 0 else 0) for axis in block.out)
    return placed_plate(plate, place) + dark_box(low, high, block.out)


def ramp_mesh(plate, thickness):
    """A wedge over two Cells, low at -Z and 1 m tall at +Z: one plate per Cell flush with its slope, the rest dark."""
    slope_normal = normalized((0.0, 2.0, -1.0))
    triangles = []
    for run in (0.5, 1.5):

        def place(corner, run=run):
            x, up, depth = corner
            # The plate's up is -Z, downhill. Each plate covers its Cell's run, so it stretches to the slope's length.
            along = run - up
            return add((x, along / 2 - 0.5, along - 1), scaled(slope_normal, depth))

        # The bevel at the low end dips out of the Cell.
        triangles += above_floor(placed_plate(plate, place))
    low_end = min(corner[2] for corners, _ in triangles for corner in corners)
    # The dark wedge, its slope `thickness` under the plates' faces. Its slope face is sunk SUNK_DEPTH further, as a
    # block's is, and cut back to the wedge's bottom and back.
    drop = thickness * math.sqrt(5)
    profile = [(drop - 1, -0.5), (1.0, -0.5), (1.0, 0.5 - drop / 2)]
    left = [(-0.5, y, z) for z, y in profile]
    right = [(0.5, y, z) for z, y in profile]
    inside = (0.0, -0.3, 0.5)
    triangles += dark_polygon(left, inside) + dark_polygon(right, inside)
    triangles += dark_polygon([left[1], left[2], right[2], right[1]], inside)
    sunk = [(drop - 1 + math.sqrt(5) * SUNK_DEPTH, -0.5), (1.0, 0.5 - drop / 2 - math.sqrt(5) / 2 * SUNK_DEPTH)]
    triangles += dark_polygon([(-0.5, sunk[0][1], sunk[0][0]), (-0.5, sunk[1][1], sunk[1][0]),
                               (0.5, sunk[1][1], sunk[1][0]), (0.5, sunk[0][1], sunk[0][0])], inside)
    # The bottom reaches out under the cut bevel.
    bottom = [(-0.5, -0.5, low_end), (-0.5, -0.5, 1.0), (0.5, -0.5, 1.0), (0.5, -0.5, low_end)]
    return triangles + dark_polygon(bottom, inside)


# Writing the .glb and the atlas


def padded(data, fill):
    return data + fill * (-len(data) % 4)


def write_glb(path, name, triangles):
    """One mesh and one primitive. A triangle is (corners, uvs), flat shaded, or (corners, uvs, normals)."""
    vertices, indices = {}, []
    for triangle in triangles:
        corners, uvs = triangle[0], triangle[1]
        flat = normalized(cross(sub(corners[1], corners[0]), sub(corners[2], corners[0])))
        normals = triangle[2] if len(triangle) == 3 else [flat] * 3
        for corner, uv, normal in zip(corners, uvs, normals):
            # Adding 0.0 turns -0.0 into 0.0, so equal vertices are one.
            vertex = tuple(round(value, 6) + 0.0 for value in (*corner, *normal, *uv))
            indices.append(vertices.setdefault(vertex, len(vertices)))
    streams = [
        ("POSITION", "VEC3", b"".join(struct.pack("<3f", *v[0:3]) for v in vertices)),
        ("NORMAL", "VEC3", b"".join(struct.pack("<3f", *v[3:6]) for v in vertices)),
        ("TEXCOORD_0", "VEC2", b"".join(struct.pack("<2f", *v[6:8]) for v in vertices)),
    ]
    views, accessors, attributes, binary = [], [], {}, b""
    for semantic, kind, data in streams:
        attributes[semantic] = len(accessors)
        accessors.append({"bufferView": len(views), "componentType": 5126, "count": len(vertices), "type": kind})
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data), "target": 34962})
        binary += data
    # The bounds glTF asks for are of the stored floats.
    stored = list(struct.iter_unpack("<3f", streams[0][2]))
    accessors[0]["min"] = [min(p[axis] for p in stored) for axis in range(3)]
    accessors[0]["max"] = [max(p[axis] for p in stored) for axis in range(3)]
    index_bytes = struct.pack(f"<{len(indices)}H", *indices)
    accessors.append({"bufferView": len(views), "componentType": 5123, "count": len(indices), "type": "SCALAR"})
    views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(index_bytes), "target": 34963})
    binary = padded(binary + index_bytes, b"\0")
    primitive = {"attributes": attributes, "indices": len(accessors) - 1, "material": 0}
    gltf = {
        "asset": {"version": "2.0", "generator": "tools/hub/export_blocks.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "materials": [{"name": name, "pbrMetallicRoughness": {"metallicFactor": 0}}],
        "meshes": [{"name": name, "primitives": [primitive]}],
        "buffers": [{"byteLength": len(binary)}],
        "bufferViews": views,
        "accessors": accessors,
    }
    json_chunk = padded(json.dumps(gltf, separators=(",", ":")).encode("utf-8"), b" ")
    with open(path, "wb") as glb:
        glb.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(json_chunk) + 8 + len(binary)))
        glb.write(struct.pack("<I4s", len(json_chunk), b"JSON") + json_chunk)
        glb.write(struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def srgb_byte(linear):
    """One channel of an MTL color, which Blender writes linear, as the sRGB value a texture holds."""
    encoded = 12.92 * linear if linear <= 0.0031308 else 1.055 * linear ** (1 / 2.4) - 0.055
    return round(255 * min(max(encoded, 0.0), 1.0))


def flat_image(material, size):
    return Image.new("RGB", (size, size), tuple(srgb_byte(channel) for channel in material["color"]))


def write_atlas(path, plate_material, dark_material):
    if plate_material["texture"]:
        # The texture alone: in the hub it replaces the material's color.
        texture = Image.open(plate_material["texture"]).convert("RGB")
        tile = texture.resize((PLATE_SIZE, PLATE_SIZE), Image.Resampling.LANCZOS)
    else:
        tile = flat_image(plate_material, PLATE_SIZE)
    wrapped = Image.new("RGB", (PLATE_SIZE + 2 * PLATE_MARGIN,) * 2)
    for x in range(-1, 2):
        for y in range(-1, 2):
            wrapped.paste(tile, (PLATE_MARGIN + x * PLATE_SIZE, PLATE_MARGIN + y * PLATE_SIZE))
    atlas = flat_image(dark_material, ATLAS_SIZE)
    atlas.paste(wrapped, (0, 0))
    atlas.save(path, optimize=True)


# Decor: each non-shell hub object as its own .glb, in the hub's frame


@dataclass(frozen=True)
class DecorPart:
    """A decor object that is also a Part type: its `props/` name, the Part's footprint in Cells, how the mesh sits in
    the footprint on each axis (`c` centered, `min` or `max` flush with that side), and the quarter turns about +Y that
    bring its front, where its screen or controls face, to -Z, as the Part frame has it."""

    name: str
    part: str
    footprint: tuple
    align: tuple
    turns: int = 0
    # The decor object whose flat screen is this one's display, when its own `screen` material is only a bezel.
    display: str = ""
    # How much bigger the Part is than the hub's object, along x, y and z once it is turned.
    scale: tuple = (1.0, 1.0, 1.0)


PART_DECOR = {
    spec.name: spec
    for spec in [
        # 6 x 2 m: x by 6 / 2.631, and y and z together by 2 / 1.072 so the screen keeps its tilt.
        DecorPart("screen2", "wide_screen", (6, 2, 1), ("c", "c", "max"), scale=(2.2805, 1.8657, 1.8657)),
        DecorPart("screen1", "small_screen", (1, 1, 1), ("c", "c", "max"), 2),
        DecorPart("screen4_body", "tiny_screen", (1, 1, 1), ("c", "c", "max")),
        DecorPart("computer_body", "computer_small", (1, 1, 1), ("c", "min", "c"), display="screen4_body"),
        DecorPart("console", "console", (1, 2, 1), ("c", "min", "max"), 2, display="screen1"),
        DecorPart("consolecontrols", "console_controls", (1, 1, 1), ("c", "c", "max"), 2),
        DecorPart("supercomputer", "supercomputer", (20, 5, 20), ("c", "c", "c")),
    ]
}
SCREEN_MATERIAL = "screen"
SWATCH_ATLAS_SIZE = 256
SWATCH_SIZE = 16
# A decor texture lands in the atlas's top left quarter; colors are a row of swatches below it.
SWATCH_ROW = 192


def turn_y(vector, quarter_turns):
    """`vector` turned about +Y by whole quarter turns."""
    x, y, z = vector
    for _ in range(quarter_turns % 4):
        x, z = z, -x
    return (x, y, z)


def screen_uvs(triangles):
    """UVs for a screen's triangles, which the hub gives none: its largest face laid flat, u along the viewer's right
    (-X, as the front faces -Z) and v down. Also the face itself: its center, normal, width and height."""
    def edges(triangle):
        a, b, c = (corner[0] for corner in triangle)
        return cross(sub(b, a), sub(c, a))

    # The face is the largest triangle that looks toward the front, so a slab's rim and back don't count.
    fronts = [(edges(t), t) for t in triangles if dot(normalized(edges(t)), (0.0, 0.0, -1.0)) > 0.5]
    if not fronts:
        raise SystemExit("a screen does not face -Z once turned")
    largest, on_face = max(fronts, key=lambda f: dot(f[0], f[0]))
    normal = normalized(largest)
    up = normalized(sub((0.0, 1.0, 0.0), scaled(normal, normal[1])))
    right = (-1.0, 0.0, 0.0)
    points = [corner[0] for triangle in triangles for corner in triangle]
    u_low, u_high = min(dot(p, right) for p in points), max(dot(p, right) for p in points)
    v_low, v_high = min(dot(p, up) for p in points), max(dot(p, up) for p in points)
    uvs = [[((dot(corner[0], right) - u_low) / (u_high - u_low), (v_high - dot(corner[0], up)) / (v_high - v_low))
            for corner in triangle] for triangle in triangles]
    # The middle of the screen's bounds across the face, on the plane of the face itself.
    center = add(add(scaled(right, (u_low + u_high) / 2), scaled(up, (v_low + v_high) / 2)),
                 scaled(normal, dot(on_face[0][0], normal)))
    face = {"face_center": [round(c, 3) for c in center], "face_normal": [round(n, 4) for n in normal],
            "face_width": round(u_high - u_low, 3), "face_height": round(v_high - v_low, 3)}
    return uvs, face


def write_swatch_atlas(path, colors, texture):
    """One atlas for a body: `texture` (a path or None) in the top left quarter, and each color a swatch in a row."""
    atlas = Image.new("RGB", (SWATCH_ATLAS_SIZE,) * 2)
    if texture:
        atlas.paste(Image.open(texture).convert("RGB").resize((SWATCH_ATLAS_SIZE // 2,) * 2, Image.Resampling.LANCZOS))
    for i, color in enumerate(colors):
        swatch = Image.new("RGB", (SWATCH_SIZE,) * 2, tuple(srgb_byte(channel) for channel in color))
        atlas.paste(swatch, (i * SWATCH_SIZE, SWATCH_ROW))
    atlas.save(path, optimize=True)


def export_part(spec, by_material, materials, display=None):
    """Writes the Part's meshes to `parts/`, in the Part's frame (its footprint's center the origin, its front -Z): its
    screen, if the object has the `screen` material, and its body, the rest on one atlas. A Part with both has
    `<part>.glb` for the body and `<part>_screen.glb`; one with only a screen has `<part>.glb`. When `display` (another
    object's triangles by material) is given, its `screen` is the Part's screen and the object's own is bezel, part of the
    body. Returns what its prefab
    needs: the footprint, the center and half extents of the box its collider is, and its screen's face (or None).
    """

    def sized(position):
        return tuple(p * k for p, k in zip(position, spec.scale))

    def turned(corner):
        position, uv, normal = corner
        return (sized(turn_y(position, spec.turns)), uv, turn_y(normal, spec.turns))

    moved = {m: [[turned(corner) for corner in triangle] for triangle in triangles] for m, triangles in by_material.items()}
    points = [corner[0] for triangles in moved.values() for triangle in triangles for corner in triangle]
    low = [min(p[a] for p in points) for a in range(3)]
    high = [max(p[a] for p in points) for a in range(3)]
    shift = []
    for axis, (mode, cells) in enumerate(zip(spec.align, spec.footprint)):
        shift.append({"c": -(low[axis] + high[axis]) / 2, "min": -cells / 2 - low[axis],
                      "max": cells / 2 - high[axis]}[mode])

    def placed(by):
        return {m: [[(add(sized(turn_y(c[0], spec.turns)), tuple(shift)), c[1], turn_y(c[2], spec.turns)) for c in triangle]
                    for triangle in triangles] for m, triangles in by.items()}

    parts = placed(by_material)
    screen = placed(display)[SCREEN_MATERIAL] if display else parts.pop(SCREEN_MATERIAL, [])
    face = None
    if screen:
        uvs_by_triangle, face = screen_uvs(screen)
        triangles = [([c[0] for c in t], uvs, [c[2] for c in t]) for t, uvs in zip(screen, uvs_by_triangle)]
        write_glb(OUT / (f"{spec.part}_screen.glb" if parts else f"{spec.part}.glb"), spec.part, triangles)
    if parts:
        colors, texture, triangles = [], None, []
        for material_name, tris in parts.items():
            material = materials[material_name]
            slot = None
            if material["texture"]:
                texture = material["texture"]
            else:
                colors.append(material["color"])
                slot = len(colors) - 1
            for t in tris:
                if slot is None:
                    uvs = [(u * 0.5, v * 0.5) for _, (u, v), _ in t]
                    if not all(0 <= u <= 0.5 and 0 <= v <= 0.5 for u, v in uvs):
                        raise SystemExit(f"{spec.part}: a texture coordinate leaves the texture")
                else:
                    uvs = [((slot * SWATCH_SIZE + SWATCH_SIZE / 2) / SWATCH_ATLAS_SIZE,
                            (SWATCH_ROW + SWATCH_SIZE / 2) / SWATCH_ATLAS_SIZE)] * 3
                triangles.append(([c[0] for c in t], uvs, [c[2] for c in t]))
        if len(colors) > SWATCH_ATLAS_SIZE // SWATCH_SIZE:
            raise SystemExit(f"{spec.part} has more colors than the atlas has swatches")
        write_glb(OUT / f"{spec.part}.glb", spec.part, triangles)
        write_swatch_atlas(OUT / f"{spec.part}.png", colors, texture)
    box_low = [low[a] + shift[a] for a in range(3)]
    box_high = [high[a] + shift[a] for a in range(3)]
    return (spec.footprint, [round((lo + hi) / 2, 3) for lo, hi in zip(box_low, box_high)],
            [round((hi - lo) / 2, 3) for lo, hi in zip(box_low, box_high)], face)


def prop_name(hub_object):
    """The file name for a hub object: Blender's mesh suffix dropped, lowercase, snake_case."""
    stem = re.sub(r"(_(Cube|Cylinder))?(\.\d+)?$", "", hub_object)
    return re.sub(r"[^a-z0-9]+", "_", stem.lower()).strip("_")


def read_decor(path):
    """Each decor object's triangles by material, as (position, uv, normal) corners, in the hub frame."""
    positions, uvs, normals = [], [], []
    decor, current, material = {}, None, None
    with open(path, encoding="utf-8") as obj:
        for line in obj:
            fields = line.split()
            if not fields:
                continue
            kind = fields[0]
            if kind == "v":
                positions.append(tuple(float(v) for v in fields[1:4]))
            elif kind == "vt":
                uvs.append((float(fields[1]), 1 - float(fields[2])))
            elif kind == "vn":
                normals.append(tuple(float(v) for v in fields[1:4]))
            elif kind == "o":
                current = None if fields[1] in SHELL else decor.setdefault(fields[1], {})
                material = None
            elif kind == "usemtl" and current is not None:
                material = current.setdefault(fields[1], [])
            elif kind == "f" and current is not None:
                corners = []
                for corner in fields[1:]:
                    index = [int(i) - 1 if i else None for i in corner.split("/")]
                    index += [None] * (3 - len(index))
                    corners.append((positions[index[0]], uvs[index[1]] if index[1] is not None else (0.0, 0.0),
                                    normals[index[2]] if index[2] is not None else None))
                for i in range(1, len(corners) - 1):
                    triangle = [corners[0], corners[i], corners[i + 1]]
                    flat = cross(sub(triangle[1][0], triangle[0][0]), sub(triangle[2][0], triangle[0][0]))
                    if dot(flat, flat) == 0:
                        continue
                    # A corner with no normal takes its triangle's.
                    material.append([(p, uv, n or normalized(flat)) for p, uv, n in triangle])
    return decor


def write_prop(path, name, by_material, materials):
    """One mesh with a primitive per material (split to stay under 16-bit indices). A material with a texture carries it
    in the file as its own; any other carries its color, which glTF wants linear, as the MTL has it."""
    chunks, views, accessors = [], [], []
    images, textures, gltf_materials, primitives = [], [], [], []
    material_index, texture_index = {}, {}
    size = 0

    def add_view(data, target=None):
        nonlocal size
        view = {"buffer": 0, "byteOffset": size, "byteLength": len(data)}
        if target:
            view["target"] = target
        views.append(view)
        data = padded(data, b"\0")
        chunks.append(data)
        size += len(data)
        return len(views) - 1

    def add_accessor(data, component, kind, count, target, **bounds):
        accessors.append({"bufferView": add_view(data, target), "componentType": component, "count": count,
                          "type": kind, **bounds})
        return len(accessors) - 1

    for material_name, triangles in by_material.items():
        if not triangles:
            continue
        material = materials[material_name]
        if material_name not in material_index:
            pbr = {"metallicFactor": 0}
            if material["texture"]:
                texture = material["texture"]
                if texture not in texture_index:
                    mime = "image/png" if texture.suffix.lower() == ".png" else "image/jpeg"
                    images.append({"bufferView": add_view(texture.read_bytes()), "mimeType": mime})
                    textures.append({"source": len(images) - 1})
                    texture_index[texture] = len(textures) - 1
                pbr["baseColorTexture"] = {"index": texture_index[texture]}
            else:
                pbr["baseColorFactor"] = [round(c, 6) for c in material["color"]] + [1]
            material_index[material_name] = len(gltf_materials)
            gltf_materials.append({"name": material_name, "pbrMetallicRoughness": pbr})
        for start in range(0, len(triangles), MAX_PRIMITIVE_TRIANGLES):
            vertices, indices = {}, []
            for triangle in triangles[start:start + MAX_PRIMITIVE_TRIANGLES]:
                for position, uv, normal in triangle:
                    vertex = tuple(round(v, 6) + 0.0 for v in (*position, *normal, *uv))
                    indices.append(vertices.setdefault(vertex, len(vertices)))
            ordered = list(vertices)
            stored = [struct.unpack("<3f", struct.pack("<3f", *v[0:3])) for v in ordered]
            bounds = {"min": [min(p[a] for p in stored) for a in range(3)],
                      "max": [max(p[a] for p in stored) for a in range(3)]}
            attributes = {}
            for semantic, kind, lo, hi, fmt in (("POSITION", "VEC3", 0, 3, "<3f"), ("NORMAL", "VEC3", 3, 6, "<3f"),
                                                ("TEXCOORD_0", "VEC2", 6, 8, "<2f")):
                data = b"".join(struct.pack(fmt, *v[lo:hi]) for v in ordered)
                extra = bounds if semantic == "POSITION" else {}
                attributes[semantic] = add_accessor(data, 5126, kind, len(ordered), 34962, **extra)
            index = add_accessor(struct.pack(f"<{len(indices)}H", *indices), 5123, "SCALAR", len(indices), 34963)
            primitives.append({"attributes": attributes, "indices": index, "material": material_index[material_name]})
    binary = b"".join(chunks)
    gltf = {
        "asset": {"version": "2.0", "generator": "tools/hub/export_blocks.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "materials": gltf_materials,
        "meshes": [{"name": name, "primitives": primitives}],
        "buffers": [{"byteLength": len(binary)}],
        "bufferViews": views,
        "accessors": accessors,
    }
    if images:
        gltf["images"], gltf["textures"] = images, textures
    json_chunk = padded(json.dumps(gltf, separators=(",", ":")).encode("utf-8"), b" ")
    with open(path, "wb") as glb:
        glb.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(json_chunk) + 8 + len(binary)))
        glb.write(struct.pack("<I4s", len(json_chunk), b"JSON") + json_chunk)
        glb.write(struct.pack("<I4s", len(binary), b"BIN\0") + binary)


# The hub's wall light the lamp is made of: a tube of the `Lights` material, about 1.94 x 0.23 x 0.22 m, in a `Plastic`
# housing with a flat back against the wall and a flat top under the ceiling. The corridors run them end to end.
LAMP_OBJECT = "MainteneceCorridor_Cube.047"
LAMP_TUBE_SIZE = (0.22, 0.23, 1.94)
LAMP_TOLERANCE = 0.03
# How far the housing reaches past its tube: its end caps, 3 cm, and no farther, since the next fixture's cap starts
# 3 cm on.
LAMP_HOUSING_MARGIN = 0.04


def read_corners(path, wanted):
    """The triangles of each wanted (object, material) as (position, normal) corners, in the hub frame."""
    positions, normals, triangles = [], [], {key: [] for key in wanted}
    current_object = current = None
    with open(path, encoding="utf-8") as obj:
        for line in obj:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == "v":
                positions.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "vn":
                normals.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "o":
                current_object, current = fields[1], None
            elif fields[0] == "usemtl":
                current = triangles.get((current_object, fields[1]))
            elif fields[0] == "f" and current is not None:
                corners = []
                for corner in fields[1:]:
                    index = corner.split("/")
                    corners.append((positions[int(index[0]) - 1], normals[int(index[2]) - 1]))
                current.extend((corners[0], corners[i], corners[i + 1]) for i in range(1, len(corners) - 1))
    return triangles


def export_lamp():
    """Writes the lamp: `lamp.glb`, its glowing tube, and `lamp_housing.glb`, the rest. They are the first wall light of
    LAMP_OBJECT, pressed to 1 m long along X, with its flat back flush with the Cell's +Z face and its flat top with
    the Cell's top, so attached by its back to a wall it hangs at the top of the wall, long along it.

    The tube is the `Lights` faces that share vertices; the housing is the `Plastic` faces in its box, grown by
    LAMP_HOUSING_MARGIN.
    """
    tube_key, housing_key = (LAMP_OBJECT, "Lights"), (LAMP_OBJECT, "Plastic")
    triangles = read_corners(HUB / "hub.obj", {tube_key, housing_key})

    def box(tris):
        points = [corner[0] for triangle in tris for corner in triangle]
        return [min(p[k] for p in points) for k in range(3)], [max(p[k] for p in points) for k in range(3)]

    # Grouped by position alone, since a corner's normal differs between the faces that share it.
    by_positions = {tuple(c[0] for c in triangle): triangle for triangle in triangles[tube_key]}
    for tile in connected_tiles(list(by_positions)):
        tube = [by_positions[positions] for positions in tile]
        low, high = box(tube)
        size = [b - a for a, b in zip(low, high)]
        if all(abs(a - b) <= LAMP_TOLERANCE for a, b in zip(sorted(size), sorted(LAMP_TUBE_SIZE))):
            break
    else:
        raise SystemExit(f"no wall light of the lamp's size in {LAMP_OBJECT}")
    housing = [
        triangle for triangle in triangles[housing_key]
        if all(low[k] - LAMP_HOUSING_MARGIN <= c[0][k] <= high[k] + LAMP_HOUSING_MARGIN for c in triangle for k in range(3))
    ]
    long_axis = size.index(max(size))
    if long_axis == 1:
        raise SystemExit("the lamp's wall light stands upright")
    low, high = box(tube + housing)
    middle = [(a + b) / 2 for a, b in zip(low, high)]
    length = high[long_axis] - low[long_axis]
    # The back is the horizontal side whose face of the fixture's box the housing's flat plate lies in, against the
    # wall. (The plate has a face on each side, so which way faces look doesn't tell.)
    across = 2 - long_axis
    area = {-1: 0.0, 1: 0.0}
    for triangle in housing:
        for side, plane in ((-1, low[across]), (1, high[across])):
            if all(abs(corner[0][across] - plane) <= EPSILON for corner in triangle):
                twice_area = cross(sub(triangle[1][0], triangle[0][0]), sub(triangle[2][0], triangle[0][0]))
                area[side] += math.sqrt(dot(twice_area, twice_area)) / 2
    back = max(area, key=area.get)
    # The quarter turns about +Y that take the back to +Z (its long axis then lies along X).
    turns = next(t for t in range(4) if turn_y(tuple(back if k == across else 0 for k in range(3)), t) == (0, 0, 1))

    def place(corner):
        position, normal = corner
        x, y, z = turn_y(sub(position, middle), turns)
        x *= 1.0 / length
        return (x, y + 0.5 - (high[1] - low[1]) / 2, z + 0.5 - (high[across] - low[across]) / 2), turn_y(normal, turns)

    for name, tris in (("lamp", tube), ("lamp_housing", housing)):
        mesh = []
        for triangle in tris:
            placed = [place(corner) for corner in triangle]
            mesh.append(([p for p, _ in placed], [(0.0, 0.0)] * 3, [n for _, n in placed]))
        write_glb(OUT / f"{name}.glb", name, mesh)
    print(f"lamp: {len(tube)} + {len(housing)} triangles, {length:.2f} m pressed to 1 m, "
          f"{high[1] - low[1]:.2f} m high, {high[across] - low[across]:.2f} m deep")


def export_decor(materials):
    decor = read_decor(HUB / "hub.obj")
    names = {hub_object: prop_name(hub_object) for hub_object in decor}
    if len(set(names.values())) != len(names):
        raise SystemExit(f"two decor objects share a file name: {names}")
    PROPS.mkdir(exist_ok=True)
    # A rerun after the hub's objects change must not leave a stale file behind. A decor object that is a Part type
    # lives in `parts/` instead.
    for stale in PROPS.glob("*.glb"):
        if stale.stem not in names.values() or stale.stem in PART_DECOR:
            stale.unlink()
    for hub_object, by_material in decor.items():
        if names[hub_object] in PART_DECOR:
            spec = PART_DECOR[names[hub_object]]
            display = {names[o]: decor[o] for o in decor}[spec.display] if spec.display else None
            footprint, center, half, face = export_part(spec, by_material, materials, display)
            print(f"{spec.part}: footprint {footprint}, collider offset {center}, half extents {half}")
            if face:
                print(f"    screen {json.dumps(face)}")
            continue
        write_prop(PROPS / f"{names[hub_object]}.glb", names[hub_object], by_material, materials)
        print(f"{names[hub_object]}: {sum(len(t) for t in by_material.values())} triangles")


def main():
    wanted = {(block.hub_object, block.material) for block in BLOCKS}
    positions, triangles = read_triangles(HUB / "hub.obj", wanted)
    materials = read_materials(HUB / "hub.mtl")
    for block in BLOCKS:
        plate, thickness = cut_plate(block, positions, triangles[(block.hub_object, block.material)])
        mesh = ramp_mesh(plate, thickness) if block.ramp else cube_mesh(block, plate, thickness)
        write_glb(OUT / f"{block.name}.glb", block.name, mesh)
        write_atlas(OUT / f"{block.name}.png", materials[block.material], materials[DARK_MATERIAL])
        print(f"{block.name}: {len(mesh)} triangles")
    export_lamp()
    export_decor(materials)


if __name__ == "__main__":
    main()
