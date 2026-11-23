"""Cuts the hub blocks out of the hub's art: one .glb mesh and one .png atlas per hub Part type.

    python tools/hub/export_blocks.py

See README.md beside this file for what it needs and writes.
"""

import json
import math
import struct
from dataclasses import dataclass
from pathlib import Path

from PIL import Image

REPO = Path(__file__).resolve().parents[2]
HUB = REPO / "assets" / "models" / "hub"
OUT = REPO / "assets" / "models" / "parts"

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


def dark_box(low, high):
    inside = scaled(add(low, high), 0.5)
    triangles = []
    for axis in range(3):
        u, v = (axis + 1) % 3, (axis + 2) % 3
        for end in (low, high):
            corners = []
            for at_u, at_v in ((low, low), (high, low), (high, high), (low, high)):
                corner = [0.0, 0.0, 0.0]
                corner[axis], corner[u], corner[v] = end[axis], at_u[u], at_v[v]
                corners.append(tuple(corner))
            triangles += dark_polygon(corners, inside)
    return triangles


def cube_mesh(block, plate, thickness):
    """A 1 m cube: the plate flush with its `out` face on a dark panel, and the other five faces dark."""

    def place(corner):
        x, y, depth = corner
        return add(add(scaled(block.right, x), scaled(block.up, y)), scaled(block.out, 0.5 + depth))

    low = tuple(-0.5 + (thickness if axis < 0 else 0) for axis in block.out)
    high = tuple(0.5 - (thickness if axis > 0 else 0) for axis in block.out)
    return placed_plate(plate, place) + dark_box(low, high)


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
    # The dark wedge, its slope `thickness` under the plates' faces.
    drop = thickness * math.sqrt(5)
    profile = [(drop - 1, -0.5), (1.0, -0.5), (1.0, 0.5 - drop / 2)]
    left = [(-0.5, y, z) for z, y in profile]
    right = [(0.5, y, z) for z, y in profile]
    inside = (0.0, -0.3, 0.5)
    triangles += dark_polygon(left, inside) + dark_polygon(right, inside)
    for i in (1, 2):
        j = (i + 1) % 3
        triangles += dark_polygon([left[i], left[j], right[j], right[i]], inside)
    # The bottom reaches out under the cut bevel.
    bottom = [(-0.5, -0.5, low_end), (-0.5, -0.5, 1.0), (0.5, -0.5, 1.0), (0.5, -0.5, low_end)]
    return triangles + dark_polygon(bottom, inside)


# Writing the .glb and the atlas


def padded(data, fill):
    return data + fill * (-len(data) % 4)


def write_glb(path, name, triangles):
    vertices, indices = {}, []
    for corners, uvs in triangles:
        normal = normalized(cross(sub(corners[1], corners[0]), sub(corners[2], corners[0])))
        for corner, uv in zip(corners, uvs):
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


if __name__ == "__main__":
    main()
