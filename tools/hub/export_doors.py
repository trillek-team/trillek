"""Cuts the hub's Door frames out of its art: one .glb mesh and one .png atlas per Door size, in `assets/models/parts/`.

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


def inside(inner, outer):
    (low, high), (outer_low, outer_high) = bounds(inner), bounds(outer)
    return all(outer_low[a] - 1e-3 <= low[a] and high[a] <= outer_high[a] + 1e-3 for a in range(3))


def merged(*parts):
    result = {}
    for part in parts:
        for material, triangles in part.items():
            result.setdefault(material, []).extend(triangles)
    return result


def export_door(name, wide, tall, frames, leaves):
    """Writes the first deep frame of `wide` x `tall` Cells, with the leaves inside its box, as one mesh."""
    for frame in frames:
        low, high = bounds(frame)
        size = [h - l for l, h in zip(low, high)]
        # The width runs along whichever horizontal axis is longer; the other is the depth.
        along_z = size[2] > size[0]
        width, depth = (size[2], size[0]) if along_z else (size[0], size[2])
        if abs(width - wide) > SIZE_TOLERANCE or abs(size[1] - tall) > SIZE_TOLERANCE or depth < MIN_DEPTH:
            continue
        mesh = merged(frame, *[leaf for leaf in leaves if inside(leaf, frame)])
        # Turned so the width is along x and the depth along z, as a Part's footprint has it.
        spec = blocks.DecorPart(name, name, (wide, tall, 1), ("c", "c", "c"), 1 if along_z else 0)
        _, center, half, _ = blocks.export_part(spec, mesh, blocks.read_materials(blocks.HUB / "hub.mtl"))
        print(f"{name}: hub box at {[round(l, 2) for l in low]}, collider offset {center}, half extents {half}")
        return
    raise SystemExit(f"{DOORS} has no {wide} x {tall} frame at least {MIN_DEPTH} m deep")


def main():
    decor = blocks.read_decor(blocks.HUB / "hub.obj")
    everything = pieces(decor[DOORS])
    # A leaf is a piece inside another's box; a frame is any other.
    leaves = [p for p in everything if any(q is not p and inside(p, q) for q in everything)]
    frames = [p for p in everything if p not in leaves]
    for name, wide, tall in SIZES:
        export_door(name, wide, tall, frames, leaves)


if __name__ == "__main__":
    main()
