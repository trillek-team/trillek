"""Cuts the hub's Doors out of its art: per Door size, a frame (.glb mesh and .png atlas) and two sliding panels (.glb
meshes), in `assets/models/parts/`.

    python tools/hub/export_doors.py

See README.md beside this file for what it needs and writes.
"""

import math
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
# The octagonal Door, cut from the airlock object: a 3 x 3 m plate with an octagonal hole and one closed leaf. The leaf's
# rim stands on the octagon this far (m) from the center along its longer axis, and each half of it slides this far
# sideways, clear of the hole's widest point.
AIRLOCK = "Airlock1_Cube.052"
OCTAGON_SIZE = 3
RIM = 1.371
# The art's airlock is only the hole's rim, an octagon with 1 m flats out to the square's sides: the hub's wall filled the
# four corners around it. They are filled here instead, in the rim's material, so the frame is the whole square.
CORNER_MATERIAL = "Plastic"
OCTAGON_OPEN = 1.45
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


def clip(polygon, side):
    """The part of a convex polygon (3D points) with `side` * x >= 0, and the points where it crosses x = 0."""
    kept, cut = [], []
    for a, b in zip(polygon, polygon[1:] + polygon[:1]):
        inside_a, inside_b = side * a[0] >= -EPSILON / 100, side * b[0] >= -EPSILON / 100
        if inside_a:
            kept.append(a)
            if abs(a[0]) < EPSILON / 100:
                cut.append(a)
        if inside_a != inside_b and abs(a[0]) >= EPSILON / 100 and abs(b[0]) >= EPSILON / 100:
            t = a[0] / (a[0] - b[0])
            crossing = tuple(p + t * (q - p) for p, q in zip(a, b))
            kept.append(crossing)
            cut.append(crossing)
    return kept, cut


def octagon_leaf(name, wide, tall, frame, middle, turns):
    """The octagonal Door's one leaf, closed in the art (a shallow pyramid in front of a flat back, the hole's rim
    between), as the two halves either side of x = 0, each a convex solid in the Part's frame: {-1 or 1: triangles}."""

    def in_part(position):
        return blocks.turn_y(blocks.sub(position, middle), turns)

    def ring(points):
        points = sorted({tuple(round(c, 4) for c in p) for p in points}, key=lambda p: math.atan2(p[1], p[0]))
        if len(points) != 8:
            raise SystemExit(f"{name}: the leaf's ring has {len(points)} corners, not 8")
        return points

    front = [in_part(c[0]) for t in frame[LIGHT_LEAF] for c in t]
    base = max(p[2] for p in front)
    # The art's apex is a hair off the axis; on it, the halves meet in a point.
    apex = (0.0, 0.0, min(p[2] for p in front))
    front_ring = ring([p for p in front if near(p[2], base)])
    # The back of the leaf: the plastic's flat face behind the pyramid, a ring a little wider than its base.
    back_z = min(p[2] for t in frame[DARK_LEAF] for c in t for p in [in_part(c[0])] if p[2] > base + EPSILON
                 and max(abs(p[0]), abs(p[1])) < tall / 2 - 0.05)
    back_ring = ring([p for t in frame[DARK_LEAF] for c in t for p in [in_part(c[0])]
                      if near(p[2], back_z) and max(abs(p[0]), abs(p[1])) < tall / 2 - 0.05 and abs(p[0]) + abs(p[1]) > 0.5])
    polygons = [[apex, a, b] for a, b in zip(front_ring, front_ring[1:] + front_ring[:1])]
    for (a, b), (c, d) in zip(zip(front_ring, front_ring[1:] + front_ring[:1]), zip(back_ring, back_ring[1:] + back_ring[:1])):
        polygons.append([a, b, d, c])
    polygons.append(back_ring)
    solid = [apex, *front_ring, *back_ring]
    inside = [sum(p[a] for p in solid) / len(solid) for a in range(3)]

    def outward(polygon):
        n = blocks.cross(blocks.sub(polygon[1], polygon[0]), blocks.sub(polygon[2], polygon[0]))
        center = [sum(p[a] for p in polygon) / len(polygon) for a in range(3)]
        return polygon if blocks.dot(n, blocks.sub(center, inside)) >= 0 else polygon[::-1]

    polygons = [outward(p) for p in polygons]
    halves = {}
    for side in (-1, 1):
        faces, cuts = [], []
        for polygon in polygons:
            kept, cut = clip(polygon, side)
            if len(kept) >= 3:
                faces.append(kept)
            cuts += cut
        # The same corner comes from each face it is on, a hair apart.
        points = sorted({tuple(round(c, 2) for c in p): p for p in cuts}.values())
        middle_yz = [sum(p[a] for p in points) / len(points) for a in range(3)]
        points.sort(key=lambda p: math.atan2(p[2] - middle_yz[2], p[1] - middle_yz[1]))
        # The cap faces away from the half it closes, toward x = 0's other side.
        cap = points
        n = blocks.cross(blocks.sub(cap[1], cap[0]), blocks.sub(cap[2], cap[0]))
        faces.append(cap if n[0] * side < 0 else cap[::-1])
        halves[side] = [(tuple(p) for p in (face[0], face[i], face[i + 1])) for face in faces for i in range(1, len(face) - 1)]
        halves[side] = [tuple(t) for t in halves[side]]
    return halves


def octagon_corners(body, middle, turns):
    """The square plate's four corners outside the octagonal rim, each a triangular prism as deep as the rim, as
    (position, uv, normal) corners in the hub frame, as `body`'s are."""
    depth = [f(blocks.turn_y(blocks.sub(c[0], middle), turns)[2] for t in triangles for c in t)
             for f in (min, max) for triangles in [[t for ts in body.values() for t in ts]]]
    half = OCTAGON_SIZE / 2
    flat = half - 1  # where a 1 m flat side ends, from the middle
    triangles = []
    for sx in (-1, 1):
        for sy in (-1, 1):
            corner = [(sx * flat, sy * half), (sx * half, sy * half), (sx * half, sy * flat)]
            for triangle in prism(corner, depth):
                normal = blocks.cross(blocks.sub(triangle[1], triangle[0]), blocks.sub(triangle[2], triangle[0]))
                length = math.sqrt(blocks.dot(normal, normal))
                normal = blocks.turn_y(tuple(n / length for n in normal), -turns)
                triangles.append([(blocks.add(blocks.turn_y(point, -turns), middle), (0.0, 0.0), normal)
                                  for point in triangle])
    return triangles


def export_octagon_door(name, frames, materials):
    """Writes the octagonal Door: the square plate with its octagonal hole as the frame, and its one leaf, split down the
    middle, as the two panels, which slide sideways."""
    for frame in frames:
        if LIGHT_LEAF not in frame:
            continue
        low, high = bounds(frame)
        size = [h - l for l, h in zip(low, high)]
        along_z = size[2] > size[0]
        width, depth = (size[2], size[0]) if along_z else (size[0], size[2])
        if abs(width - OCTAGON_SIZE) > SIZE_TOLERANCE or abs(size[1] - OCTAGON_SIZE) > SIZE_TOLERANCE:
            continue
        turns = 1 if along_z else 0
        middle = [(l + h) / 2 for l, h in zip(low, high)]
        spec = blocks.DecorPart(name, name, (OCTAGON_SIZE, OCTAGON_SIZE, 1), ("c", "c", "c"), turns)

        def in_part(position):
            return blocks.turn_y(blocks.sub(position, middle), turns)

        def is_leaf(triangle):
            # The leaf's own triangles: those on its apex, and its rim, the octagon ring at the front of the hole.
            for corner in triangle:
                x, y, _ = in_part(corner[0])
                if abs(x) < EPSILON and abs(y) < EPSILON:
                    return True
                if abs(max(abs(x), abs(y)) - RIM) < 0.005:
                    return True
            return False

        body = {m: [t for t in triangles if not is_leaf(t)] for m, triangles in frame.items() if m != LIGHT_LEAF}
        body[CORNER_MATERIAL] = body.get(CORNER_MATERIAL, []) + octagon_corners(body, middle, turns)
        _, center, half, _ = blocks.export_part(spec, body, materials)
        halves = octagon_leaf(name, OCTAGON_SIZE, OCTAGON_SIZE, frame, middle, turns)
        color = [blocks.srgb_byte(c) for c in materials[LIGHT_LEAF]["color"]]
        for side, triangles in halves.items():
            which = "left" if side < 0 else "right"
            blocks.write_glb(blocks.OUT / f"{name}_panel_{which}.glb", f"{name}_panel_{which}",
                             [(corners, [(0.0, 0.0)] * 3) for corners in triangles])
            print(f"    panel_{which}: {LIGHT_LEAF} {color}, open offset [{side * OCTAGON_OPEN}, 0, 0]")
        print(f"{name}: hub box at {[round(l, 2) for l in low]}, collider offset {center}, half extents {half}")
        return
    raise SystemExit(f"the airlock has no {OCTAGON_SIZE} x {OCTAGON_SIZE} frame")


def main():
    decor = blocks.read_decor(blocks.HUB / "hub.obj")
    materials = blocks.read_materials(blocks.HUB / "hub.mtl")
    everything = pieces(decor[DOORS])
    for name, wide, tall in SIZES:
        export_door(name, wide, tall, everything, materials)
    export_octagon_door("door_3x3", pieces(decor[AIRLOCK]), materials)


if __name__ == "__main__":
    main()
