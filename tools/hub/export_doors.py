"""Cuts the hub's Doors out of its art: per Door size, a frame (.glb mesh and .png atlas) and two sliding panels (.glb
meshes), in `assets/models/parts/`.

    python tools/hub/export_doors.py

See README.md beside this file for what it needs and writes.
"""

import sys
from pathlib import Path

# export_blocks.py holds the reading, meshing and writing the hub tools share.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_blocks as blocks  # noqa: E402

DOORS = "Doors_Cube.042"

# A Door size: the Part type, and its footprint in Cells (wide, tall) as the Part's frame has it.
SIZES = [("door_2x3", 2, 3), ("door_4x3", 4, 3), ("door_6x4", 6, 4)]

# The hub's door frames are 0.5 m deep, or 0.25 m for the thin ones, which reuse their size's mesh.
MIN_DEPTH = 0.4
# How far a frame's size may be from its footprint's, in meters.
SIZE_TOLERANCE = 0.05

# The hub draws each Door open: its two leaves slid into the jambs, so only a band of each shows, fused to the frame.
# The light leaf is LIGHT_LEAF, the dark one DARK_LEAF.
LIGHT_LEAF = "Front_panel"
DARK_LEAF = "Plastic"
# How far a closed panel's outer edge stays inside the frame's side, so it never fights the side's face.
PANEL_INSET = 0.01
EPSILON = 1e-3


def pieces(by_material):
    """The object's triangles grouped into pieces that share no vertex, each as its triangles by material, in file
    order."""
    parent = {}

    def root(point):
        while parent.setdefault(point, point) != point:
            point = parent[point]
        return point

    def key(corner):
        return tuple(round(c, 4) for c in corner[0])

    everything = [(material, triangle) for material, triangles in by_material.items() for triangle in triangles]
    for _, triangle in everything:
        for corner in triangle[1:]:
            parent[root(key(corner))] = root(key(triangle[0]))
    grouped = {}
    for material, triangle in everything:
        grouped.setdefault(root(key(triangle[0])), {}).setdefault(material, []).append(triangle)
    return list(grouped.values())


def bounds(piece):
    points = [corner[0] for triangles in piece.values() for triangle in triangles for corner in triangle]
    return [min(p[a] for p in points) for a in range(3)], [max(p[a] for p in points) for a in range(3)]


def near(a, b):
    return abs(a - b) <= EPSILON


class Band:
    """The part of one leaf the hub shows, in the Part's frame: the jamb it slides into (`side`, -1 or 1 along x, and
    `jamb`, the jamb's inner face), where its edge stands open (`edge`), and its depth along z."""

    def __init__(self, points):
        bottom = min(p[1] for p in points)
        xs = sorted({round(p[0], 4) for p in points if near(p[1], bottom)})
        if len(xs) != 2:
            raise SystemExit(f"a leaf's band has {len(xs)} corners on the floor, not 2")
        self.jamb, self.edge = sorted(xs, key=abs, reverse=True)
        self.side = 1 if self.jamb > 0 else -1
        self.bottom = bottom
        self.depth = (min(p[2] for p in points), max(p[2] for p in points))
        self.points = points


def prism(polygon, depth):
    """A convex polygon in x and y extruded along z over `depth`, as outward triangles."""
    area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(polygon, polygon[1:] + polygon[:1]))
    if area < 0:
        polygon = polygon[::-1]
    low, high = depth
    triangles = []
    for i in range(1, len(polygon) - 1):
        a, b, c = polygon[0], polygon[i], polygon[i + 1]
        triangles.append(((*a, high), (*b, high), (*c, high)))
        triangles.append(((*a, low), (*c, low), (*b, low)))
    for a, b in zip(polygon, polygon[1:] + polygon[:1]):
        triangles.append(((*a, low), (*b, low), (*b, high)))
        triangles.append(((*a, low), (*b, high), (*a, high)))
    return triangles


def panel(band, light, half_width):
    """The closed panel of `band`'s leaf: from the frame's side, inset, to where the two leaves meet, at x = 0 up to
    where the opening's top corners are cut, then leaning as they do, away from the light leaf's jamb, to the top.
    Cut at its reflex corners into convex pieces."""
    s = band.side
    kink = max(p[1] for p in light.points if near(p[0], light.edge))
    top = max(p[1] for p in light.points)
    # Across the top of the light leaf's band: the opening's corner cut meets the top at `cut`, its edge at `lean`.
    top_xs = sorted({round(p[0], 4) for p in light.points if near(p[1], top)}, key=lambda x: abs(x - light.jamb))
    cut = abs(top_xs[0] - light.jamb)
    lean = top_xs[-1] - light.edge
    if not 0 < abs(lean) < abs(light.jamb) - cut:
        raise SystemExit("the leaves' meeting edge leans past the opening's cut corner")
    outer = s * (half_width - PANEL_INSET)
    convex = [
        [(s * abs(band.jamb), band.bottom), (outer, band.bottom), (outer, kink), (s * abs(band.jamb), kink)],
        [(0.0, band.bottom), (s * abs(band.jamb), band.bottom), (s * abs(band.jamb), kink), (0.0, kink)],
        [(0.0, kink), (s * abs(band.jamb), kink), (s * (abs(band.jamb) - cut), top), (lean, top)],
    ]
    return [triangle for polygon in convex for triangle in prism(polygon, band.depth)]


def export_door(name, wide, tall, frames, materials):
    """Writes the first deep frame of `wide` x `tall` Cells, without its leaves, and the two leaves as closed panels."""
    for frame in frames:
        low, high = bounds(frame)
        size = [h - l for l, h in zip(low, high)]
        # The width runs along whichever horizontal axis is longer; the other is the depth.
        along_z = size[2] > size[0]
        width, depth = (size[2], size[0]) if along_z else (size[0], size[2])
        if abs(width - wide) > SIZE_TOLERANCE or abs(size[1] - tall) > SIZE_TOLERANCE or depth < MIN_DEPTH:
            continue
        if LIGHT_LEAF not in frame or DARK_LEAF not in frame:
            raise SystemExit(f"{name}: the frame has no {LIGHT_LEAF} and {DARK_LEAF} leaves")
        turns = 1 if along_z else 0
        # Turned so the width is along x and the depth along z, as a Part's footprint has it, and centered on it.
        spec = blocks.DecorPart(name, name, (wide, tall, 1), ("c", "c", "c"), turns)
        body = {m: triangles for m, triangles in frame.items() if m not in (LIGHT_LEAF, DARK_LEAF)}
        _, center, half, _ = blocks.export_part(spec, body, materials)
        middle = [(l + h) / 2 for l, h in zip(low, high)]

        def in_part(position):
            return blocks.turn_y(blocks.sub(position, middle), turns)

        light, dark = (Band([in_part(c[0]) for t in frame[m] for c in t]) for m in (LIGHT_LEAF, DARK_LEAF))
        if light.side == dark.side:
            raise SystemExit(f"{name}: both leaves slide into the same jamb")
        half_width = width / 2
        for band, material in ((light, LIGHT_LEAF), (dark, DARK_LEAF)):
            which = "left" if band.side < 0 else "right"
            triangles = [(corners, [(0.0, 0.0)] * 3) for corners in panel(band, light, half_width)]
            blocks.write_glb(blocks.OUT / f"{name}_panel_{which}.glb", f"{name}_panel_{which}", triangles)
            color = [blocks.srgb_byte(c) for c in materials[material]["color"]]
            print(f"    panel_{which}: {material} {color}, open offset [{round(band.edge, 3)}, 0, 0]")
        print(f"{name}: hub box at {[round(l, 2) for l in low]}, collider offset {center}, half extents {half}")
        return
    raise SystemExit(f"{DOORS} has no {wide} x {tall} frame at least {MIN_DEPTH} m deep")


def main():
    decor = blocks.read_decor(blocks.HUB / "hub.obj")
    materials = blocks.read_materials(blocks.HUB / "hub.mtl")
    everything = pieces(decor[DOORS])
    for name, wide, tall in SIZES:
        export_door(name, wide, tall, everything, materials)


if __name__ == "__main__":
    main()
