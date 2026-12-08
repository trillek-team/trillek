"""Plans the three build platforms outside the hub's Airlocks: a walkway out of each one's outer Door, two ramps down,
and a railed, lit floor.

    python tools/hub/plan_platforms.py

Writes `platforms.json` beside this file, the Parts `build_hub.js` puts in the Seed with `decor.json`'s. It reads the
Seed for what is already there and stops when a Part would land in a filled Cell. See README.md beside this file.

The south wing's cross corridor ends in an Airlock's outer Door at each end (x = -14 and x = 15), and the south
corridor's Airlock tube in a third (z = 46), toward the art's third airlock, past the unbuilt docking bay. The south
one's end is read from the Seed: its outer Door is the `door_3x3` furthest along +z. From each:

- **The walkway** runs WALKWAY Cells straight out, as wide as the airlock's wall frame and level with its floor, with a
  railing along each edge row, so the lanes between them are as wide as the airlock.
- **The ramps** go down DROP Cells, a `hub_ramp` a Cell down, in every lane, on the platform's near edge. The high one
  stands on blocks.
- **The platform** is SIZE x SIZE Cells of `hub_floor`, centered on the walkway, with a railing all around its edge
  but where the ramps come in.
- **A lamp** lies on the floor against a railing every LAMP_EVERY Cells along it, on the inside, in the corner between
  the two, lighting the floor. The platform's corners have none.

A railing's drop, where its braces lean, faces out: the art's railing is one-handed, so it has a corner Part of its own.
The runs between corners are `railing_5`s, and `railing_1`s for what is left.
"""

import json
import math

from plan_hub import load_part_type, oriented
from export_blocks import REPO

SEED = REPO / "assets" / "seeds" / "hub.json"
OUT = REPO / "tools" / "hub" / "platforms.json"

WALKWAY = 14
DROP = 2
SIZE = 50
LAMP_EVERY = 4
RAMP_RUN = 2  # a hub_ramp goes down 1 m over 2 Cells

# Each Airlock: where its outer Door is along the way out, the way out, its wall frame's Cells across (the edge rows
# are the frame's own walls, the rest its lanes), and the y of its floor.
AIRLOCKS = [
    ("west", -14, (-1, 0, 0), range(36, 41), 1),
    ("east", 15, (1, 0, 0), range(36, 41), 1),
]


def south_airlock(seeded):
    """The south Airlock as AIRLOCKS has the others, from its outer Door in the Seed: the door_3x3 furthest along +z."""
    doors = [p for p in seeded if p["type"] == "door_3x3" and p["orientation"] == 0]
    if not doors:
        raise SystemExit("the Seed has no south Airlock; run plan_airlocks.py and build_hub.js --decor first")
    door = max(doors, key=lambda p: p["anchor"]["z"])
    x, y, z = (door["anchor"][axis] for axis in "xyz")
    # The Door's 3 lanes, and a wall on each side of them.
    return ("south", z, (0, 0, 1), range(x - 1, x + 4), y - 1)

# A railing's own frame: it runs along +x, and its braces lean toward +z, over the drop. A corner's arms run to -x and
# -z, with the drops to +x and +z. A lamp is long along its own x with flat back (+z) and top (+y) faces, so upside down
# with its back to a railing it lies in the corner between the floor and the railing.
RAILING_RUN = (1, 0, 0)
RAILING_DROP = (0, 0, 1)
CORNER_DROPS = ((1, 0, 0), (0, 0, 1))


def turned(vector, orientation):
    return oriented(vector, orientation)


def spin_taking(pairs):
    """The orientation, top kept up, that turns each (source, target) pair's source to its target."""
    for o in range(24):
        if turned((0, 1, 0), o) == (0, 1, 0) and all(turned(s, o) == t for s, t in pairs):
            return o
    raise SystemExit(f"no orientation turns {pairs}")


def lamp_orientation(railing):
    """Upside down (its flat top on the Cell's floor), its back toward `railing`, the way to the railing beside it."""
    for o in range(24):
        if turned((0, 1, 0), o) == (0, -1, 0) and turned((0, 0, 1), o) == railing:
            return o
    raise SystemExit(f"no lamp orientation backs onto {railing}")


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def neg(a):
    return tuple(-x for x in a)


def railing_runs(cells, run, drop):
    """Railing Parts along `cells` (in order along `run`, gaps allowed): each unbroken stretch is railing_5s, then
    railing_1s, its drop toward `drop`."""
    # A straight railing runs either way along its run; only its drop picks a side.
    orientation = next(o for o in range(24) if turned((0, 1, 0), o) == (0, 1, 0) and turned(RAILING_DROP, o) == drop
                       and turned(RAILING_RUN, o) in (run, neg(run)))
    # A railing_5 spans its run; it is anchored at its lowest Cell whichever way it runs.
    parts, stretch = [], []

    def flush():
        i = 0
        while i < len(stretch):
            length = 5 if len(stretch) - i >= 5 else 1
            piece = stretch[i:i + length]
            anchor = tuple(min(c[a] for c in piece) for a in range(3))
            parts.append((f"railing_{length}", anchor, orientation))
            i += length
        stretch.clear()

    for cell in cells:
        if cell is None:
            flush()
        else:
            stretch.append(cell)
    flush()
    return parts


def ring_edges(corner_low, corner_high, y):
    """The platform's four edges between its corners, each as (cells in order, run, drop), and its corners as (cell,
    drops), for a ring of Cells at `y` from (x0, z0) to (x1, z1)."""
    (x0, z0), (x1, z1) = corner_low, corner_high
    edges = [
        ([(x, y, z0) for x in range(x0 + 1, x1)], (1, 0, 0), (0, 0, -1)),
        ([(x, y, z1) for x in range(x0 + 1, x1)], (1, 0, 0), (0, 0, 1)),
        ([(x0, y, z) for z in range(z0 + 1, z1)], (0, 0, 1), (-1, 0, 0)),
        ([(x1, y, z) for z in range(z0 + 1, z1)], (0, 0, 1), (1, 0, 0)),
    ]
    corners = [
        ((x0, y, z0), ((-1, 0, 0), (0, 0, -1))),
        ((x1, y, z0), ((1, 0, 0), (0, 0, -1))),
        ((x0, y, z1), ((-1, 0, 0), (0, 0, 1))),
        ((x1, y, z1), ((1, 0, 0), (0, 0, 1))),
    ]
    return edges, corners


def ring_order(corner_low, corner_high, y):
    """The ring's Cells in order around it, from its low corner, so lamps space evenly past the corners."""
    (x0, z0), (x1, z1) = corner_low, corner_high
    ring = [(x, y, z0) for x in range(x0, x1)]
    ring += [(x1, y, z) for z in range(z0, z1)]
    ring += [(x, y, z1) for x in range(x1, x0, -1)]
    ring += [(x0, y, z) for z in range(z1, z0, -1)]
    return ring


def plan_airlock(opening, out, frame, floor_y):
    parts = []
    across = (0, 0, 1) if out[0] else (1, 0, 0)
    sign = out[0] + out[2]
    lanes = frame[1:-1]
    edge_rows = (frame[0], frame[-1])

    def cell(d, a, y):
        """The Cell `d` Cells out past the opening, at `a` across (a Cell coordinate) and at `y`."""
        return (opening + sign * d, y, a) if out[0] else (a, y, opening + sign * d)

    # The walkway, and its railings.
    for d in range(1, WALKWAY + 1):
        for a in frame:
            parts.append(("hub_floor", cell(d, a, floor_y), 0))
    # Each lamp as (its railing's Cell, the way from the railing into the floor it lies on).
    lamps = []
    for row, drop in ((edge_rows[0], neg(across)), (edge_rows[1], across)):
        run = [cell(d, row, floor_y + 1) for d in range(1, WALKWAY + 1)]
        parts += railing_runs(run, tuple(abs(o) for o in out), drop)
        lamps += [(c, neg(drop)) for i, c in enumerate(run) if i % LAMP_EVERY == 0]

    # The platform, its far side SIZE Cells out from the walkway's end, centered across on the walkway.
    platform_y = floor_y - DROP
    near = WALKWAY + 1
    middle = (frame[0] + frame[-1]) / 2
    across_low = math.floor(middle - SIZE / 2 + 0.5)
    across_cells = range(across_low, across_low + SIZE)
    for d in range(near, near + SIZE):
        for a in across_cells:
            parts.append(("hub_floor", cell(d, a, platform_y), 0))

    # The ramps, a hub_ramp a Cell down in every lane, each rising toward the hub; the higher ones stand on blocks.
    ramp_orientation = spin_taking([((0, 0, 1), neg(out))])
    taken = set()
    for step in range(DROP):
        y = floor_y - step
        d = near + step * RAMP_RUN
        for a in lanes:
            ends = [cell(d, a, y), cell(d + 1, a, y)]
            parts.append(("hub_ramp", tuple(min(c[i] for c in ends) for i in range(3)), ramp_orientation))
            for below in range(platform_y + 1, y):
                for e in ends:
                    parts.append(("hub_floor", (e[0], below, e[2]), 0))
                    taken.add((e[0], below, e[2]))

    # The platform's railing, around its edge but where the ramps' blocks are.
    corners_cells = [cell(near, across_cells[0], platform_y + 1), cell(near + SIZE - 1, across_cells[-1], platform_y + 1)]
    low = (min(c[0] for c in corners_cells), min(c[2] for c in corners_cells))
    high = (max(c[0] for c in corners_cells), max(c[2] for c in corners_cells))
    rail_y = platform_y + 1
    edges, corners = ring_edges(low, high, rail_y)
    for cells, run, drop in edges:
        parts += railing_runs([c if c not in taken else None for c in cells], run, drop)
    for corner_cell, drops in corners:
        parts.append(("railing_corner", corner_cell, corner_orientation(drops)))
    for i, c in enumerate(ring_order(low, high, rail_y)):
        corner = c[0] in (low[0], high[0]) and c[2] in (low[1], high[1])
        if i % LAMP_EVERY == 0 and c not in taken and not corner:
            inward = ((0, 0, 1) if c[2] == low[1] else (0, 0, -1) if c[2] == high[1]
                      else (1, 0, 0) if c[0] == low[0] else (-1, 0, 0))
            lamps.append((c, inward))
    # A lamp whose Cell another Part fills (where the ramps come in) is left out.
    filled = {c for part_type, anchor, orientation in parts for c in cells_of(part_type, anchor, orientation)}
    parts += [("lamp", add(c, inward), lamp_orientation(neg(inward))) for c, inward in lamps
              if add(c, inward) not in filled]
    return parts


def corner_orientation(drops):
    """The orientation that turns a corner's two drops (+x and +z in its frame) to `drops`, either way round."""
    for pairs in (list(zip(CORNER_DROPS, drops)), list(zip(CORNER_DROPS, drops[::-1]))):
        try:
            return spin_taking(pairs)
        except SystemExit:
            continue
    raise SystemExit(f"no corner orientation drops to {drops}")


def footprint(part_type, orientation):
    size = load_part_type(part_type)[0]
    turned_size = turned(size, orientation)
    return tuple(abs(s) for s in turned_size)


def cells_of(part_type, anchor, orientation):
    size = footprint(part_type, orientation)
    return {(anchor[0] + dx, anchor[1] + dy, anchor[2] + dz)
            for dx in range(size[0]) for dy in range(size[1]) for dz in range(size[2])}


def main():
    seed = json.loads(SEED.read_text(encoding="utf-8"))
    seeded = seed["structures"][0]["parts"]["parts"]
    # The Seed may hold the last plan's Parts already; they are what this one replaces, not what is in its way.
    previous = set()
    if OUT.exists():
        previous = {(p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"]) for p in json.loads(OUT.read_text())["parts"]}
    filled = set()
    for p in seeded:
        anchor = (p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"])
        if anchor in previous:
            continue
        size = footprint(p["type"], p["orientation"])
        filled |= {(anchor[0] + dx, anchor[1] + dy, anchor[2] + dz)
                   for dx in range(size[0]) for dy in range(size[1]) for dz in range(size[2])}
    parts = []
    for _name, opening, out, frame, floor_y in [*AIRLOCKS, south_airlock(seeded)]:
        parts += plan_airlock(opening, out, list(frame), floor_y)
    cells = {}
    for part_type, anchor, orientation in parts:
        size = footprint(part_type, orientation)
        for dx in range(size[0]):
            for dy in range(size[1]):
                for dz in range(size[2]):
                    c = (anchor[0] + dx, anchor[1] + dy, anchor[2] + dz)
                    if c in cells:
                        raise SystemExit(f"{part_type} at {anchor} and {cells[c]} share {c}")
                    cells[c] = (part_type, anchor)
    clash = sorted(c for c in cells if c in filled)
    if clash:
        raise SystemExit(f"the Seed already fills {clash[:10]}")
    lines = [json.dumps({"anchor": {"x": c[0], "y": c[1], "z": c[2]}, "orientation": o, "type": t},
                        separators=(",", ":")) for t, c, o in parts]
    OUT.write_text('{"parts": [\n' + ",\n".join("\t" + line for line in lines) + "\n]}\n", encoding="utf-8", newline="\n")
    counts = {}
    for t, _c, _o in parts:
        counts[t] = counts.get(t, 0) + 1
    print(f"{len(parts)} Parts: " + ", ".join(f"{n} {t}" for t, n in sorted(counts.items())))


if __name__ == "__main__":
    main()
