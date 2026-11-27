"""Cuts the hub's railing out of its art: one .glb mesh and one .png atlas per railing Part type, in
`assets/models/parts/`.

    python tools/hub/export_railings.py

See README.md beside this file for what it needs and writes.
"""

import sys
from pathlib import Path

# export_blocks.py holds the reading, meshing and writing the hub tools share.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_blocks as blocks  # noqa: E402

RAILING = "Railing2_Cube.029"

# The level middle of the balcony railing's north side, along x in the hub frame, each slab whole Cells: its pieces
# break at every Cell edge and at each post, so a slab cuts out with no triangle crossing its ends. Its far side, the
# corners and the sloped runs beside them, stay behind.
NORTH_SIDE_BELOW_Z = -1.9
LEVEL_FLOOR_Y = 5.98
CELL_EDGE_X = -4.486
# A railing's run of Cells along x: (Part type, the first Cell edge, how many Cells).
RUNS = [("railing_1", CELL_EDGE_X, 1), ("railing_5", CELL_EDGE_X - 1, 5)]
EDGE_TOLERANCE = 0.01

# The hub's handrail is 1.25 m high, over a Cell, so a railing is pressed to 1 m: a lamp on top of it fills the Cell
# above, and nothing pokes into it.
HEIGHT = 1.0
# Half the width of a post, along the run, in the art: a corner keeps its arms' posts whole.
POST_HALF_WIDTH = 0.03


def by_material_where(by_material, keep):
    return {m: [t for t in triangles if keep(t)] for m, triangles in by_material.items()}


def slab(by_material, low_x, high_x):
    """The north side's triangles from `low_x` to `high_x`, which must meet no triangle that crosses either end."""
    north = by_material_where(by_material, lambda t: all(c[0][2] < NORTH_SIDE_BELOW_Z for c in t))
    inside = lambda x: low_x - EDGE_TOLERANCE <= x <= high_x + EDGE_TOLERANCE  # noqa: E731
    crossing = [t for ts in north.values() for t in ts
                if any(inside(c[0][0]) for c in t) and not all(inside(c[0][0]) for c in t)
                and any(low_x + EDGE_TOLERANCE < c[0][0] < high_x - EDGE_TOLERANCE for c in t)]
    if crossing:
        raise SystemExit(f"{len(crossing)} railing triangles cross x = {low_x:.3f} or {high_x:.3f}")
    cut = by_material_where(north, lambda t: all(inside(c[0][0]) for c in t))
    if any(c[0][1] < LEVEL_FLOOR_Y for ts in cut.values() for t in ts for c in t):
        raise SystemExit(f"the railing from x = {low_x:.3f} to {high_x:.3f} is not level")
    return {m: ts for m, ts in cut.items() if ts}


def centered(by_material):
    """Moved so the handrail's middle is on x = 0, z = 0 and the railing's foot on y = 0."""
    points = [c[0] for ts in by_material.values() for t in ts for c in t]
    middle = [(min(p[a] for p in points) + max(p[a] for p in points)) / 2 for a in range(3)]
    middle[1] = min(p[1] for p in points)
    return {m: [[(blocks.sub(c[0], tuple(middle)), c[1], c[2]) for c in t] for t in ts] for m, ts in by_material.items()}


def clipped(triangle, axis, at):
    """The triangle's part where `axis` <= `at`, as triangles, and the segment it was cut along, if any. The cut edge
    takes interpolated corners."""
    def lerp(a, b, k):
        return tuple(x + (y - x) * k for x, y in zip(a, b))

    kept, cut = [], []
    for i, here in enumerate(triangle):
        there = triangle[(i + 1) % 3]
        here_in, there_in = here[0][axis] <= at, there[0][axis] <= at
        if here_in:
            kept.append(here)
        if here_in != there_in:
            k = (at - here[0][axis]) / (there[0][axis] - here[0][axis])
            corner = (lerp(here[0], there[0], k), lerp(here[1], there[1], k), here[2])
            kept.append(corner)
            cut.append(corner[0])
    return [t for t in ([kept[0], kept[i], kept[i + 1]] for i in range(1, len(kept) - 1)) if has_area(t)], cut


def has_area(triangle):
    """Whether a triangle isn't a sliver: a cut through a corner leaves one with no area, which has no normal."""
    edges = blocks.cross(blocks.sub(triangle[1][0], triangle[0][0]), blocks.sub(triangle[2][0], triangle[0][0]))
    return blocks.dot(edges, edges) > 1e-14


def caps(segments, axis):
    """Closes the cut: the segments chained into loops, each fanned into triangles facing +`axis`. A cut piece is a
    closed solid, so its section is a loop; a thin plate's open section is no loop and stays open."""
    key = lambda p: tuple(round(c, 5) for c in p)  # noqa: E731
    ends = {}
    for a, b in segments:
        ends.setdefault(key(a), []).append((a, b))
        ends.setdefault(key(b), []).append((b, a))
    used, triangles = set(), []
    outward = tuple(1.0 if a == axis else 0.0 for a in range(3))
    for start, _ in segments:
        loop, here = [], start
        while True:
            step = next(((a, b) for a, b in ends.get(key(here), []) if (key(a), key(b)) not in used), None)
            if step is None:
                break
            used.add((key(step[0]), key(step[1])))
            used.add((key(step[1]), key(step[0])))
            loop.append(step[0])
            here = step[1]
            if key(here) == key(start):
                break
        if len(loop) < 3 or key(here) != key(start):
            continue
        for i in range(1, len(loop) - 1):
            corners = [loop[0], loop[i], loop[i + 1]]
            if blocks.dot(blocks.cross(blocks.sub(corners[1], corners[0]), blocks.sub(corners[2], corners[0])), outward) < 0:
                corners = corners[::-1]
            triangle = [(c, (0.0, 0.0), outward) for c in corners]
            if has_area(triangle):
                triangles.append(triangle)
    return triangles


def corner(one_cell):
    """Two arms of the 1 m railing meeting at its post, its handrail on the corner's inside and its braces leaning out
    over the two drops (+x and +z): one arm runs to -x, the other to -z. The railing is one-handed (its brace leans one
    way), so the arms are both its -x half, the second turned a quarter about +Y. Each is cut just past its post and its
    cut ends closed."""
    posts = [c[0] for ts in one_cell.values() for t in ts for c in t if abs(c[0][0]) < POST_HALF_WIDTH + 0.01]
    past_post = max(p[0] for p in posts)

    def arm(turns, axis):
        result = {}
        for material, triangles in one_cell.items():
            segments = []
            for triangle in triangles:
                turned = [(blocks.turn_y(p, turns), uv, blocks.turn_y(n, turns)) for p, uv, n in triangle]
                kept, cut = clipped(turned, axis, past_post)
                result.setdefault(material, []).extend(kept)
                if len(cut) == 2:
                    segments.append(cut)
            result[material].extend(caps(segments, axis))
        return result

    # One quarter turn about +Y takes the -x half to -z, and its brace from +z to +x.
    return {m: ts for m, ts in blocks_merged(arm(0, 0), arm(1, 2)).items() if ts}


def blocks_merged(*parts):
    result = {}
    for part in parts:
        for material, triangles in part.items():
            result.setdefault(material, []).extend(triangles)
    return result


def export(spec, by_material, materials):
    footprint, center, half, _ = blocks.export_part(spec, by_material, materials)
    print(f"{spec.part}: footprint {footprint}, collider offset {center}, half extents {half}, "
          f"{sum(len(t) for t in by_material.values())} triangles")


def main():
    decor = blocks.read_decor(blocks.HUB / "hub.obj")
    materials = blocks.read_materials(blocks.HUB / "hub.mtl")
    railing = decor[RAILING]
    one_cell = None
    for part, low_x, cells in RUNS:
        cut = centered(slab(railing, low_x, low_x + cells))
        if cells == 1:
            one_cell = cut
        tall = max(c[0][1] for ts in cut.values() for t in ts for c in t)
        spec = blocks.DecorPart(part, part, (cells, 1, 1), ("c", "min", "c"), scale=(1.0, HEIGHT / tall, 1.0))
        export(spec, cut, materials)
    tall = max(c[0][1] for ts in one_cell.values() for t in ts for c in t)
    # Flush with the footprint's -x and -z sides, where the arms end, so the post stays near the Cell's middle.
    spec = blocks.DecorPart("railing_corner", "railing_corner", (1, 1, 1), ("min", "min", "min"),
                            scale=(1.0, HEIGHT / tall, 1.0))
    export(spec, corner(one_cell), materials)


if __name__ == "__main__":
    main()
