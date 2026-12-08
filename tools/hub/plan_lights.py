"""Finds where the hub's lamps go and writes lights.json.

Run it from the repo root:  python tools/hub/plan_lights.py

The hub's model has 611 light fixtures (the `Lights` material). It joins each fixture's faces, then keeps one whenever
none kept is within SPACING m, the biggest first so a strip beats a bulb. Each kept fixture becomes a `lamp` Part in the
empty Cell next to the Seed's shell that is nearest it, so it joins the Structure, and never in a Door's Cell
(`decor.json`'s and `airlocks.json`'s Doors), nor in an Airlock's chamber, which `plan_airlocks.py` lights. The lamp's mesh (`lamp.glb` and `lamp_housing.glb`, a wall light of the model's) is long
along its X with a flat back on its Cell's +Z face and a flat top on its +Y face, so the orientation puts the back
against the shell, and the top too where the shell has a corner. It reads the Seed with its lamps left out, so running
it again gives the same file. It leaves out `platforms.json`'s Parts too, which are outside the hub.
"""

import collections
import json
import math
import pathlib
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from plan_hub import oriented  # noqa: E402  the grid's 24 orientations, as the game has them
from plan_platforms import cells_of  # noqa: E402
OBJ = REPO / "assets" / "models" / "hub" / "hub.obj"
SEED = REPO / "assets" / "seeds" / "hub.json"
DECOR = REPO / "tools" / "hub" / "decor.json"
AIRLOCKS = REPO / "tools" / "hub" / "airlocks.json"
PLATFORMS = REPO / "tools" / "hub" / "platforms.json"
OUT = REPO / "tools" / "hub" / "lights.json"

# Cell (x, y, z) is centered at (x, y, z + 0.8) in hub.obj (see plan_hub.py), and the Seed's Cells are plan_hub's less
# its ROOT, (-3, -1, 2).
GRID_Z = 0.8
SEED_SHIFT = (3, 1, -2)
# A kept fixture's nearest neighbor is at least this far, in meters.
SPACING = 2.0
# The farthest from its fixture a lamp's Cell may be, in Cells; farther means the fixture is outside the hub.
REACH = 1.6

# The Part types a lamp can hang on, and the footprints of the rest.
SOLID = {"hub_floor", "hub_floor_marked", "hub_wall", "hub_ceiling", "cube", "root"}
FOOTPRINTS = {
    "hub_ramp": (1, 1, 2),
    "wedge": (1, 1, 1),
    "console": (1, 2, 1),
    "vidstand": (1, 2, 1),
    "wide_screen": (6, 2, 1),
    "supercomputer": (20, 5, 20),
}
# A Door's footprint, before its orientation turns it. A Door is a Cell deep, and its Cells are where a lamp would be
# in its way, so they are kept clear of lamps.
DOORS = {"door_2x3": (2, 3, 1), "door_3x3": (3, 3, 1), "door_4x3": (4, 3, 1), "door_6x4": (6, 4, 1)}

FACE_STEPS = [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)]


def read_fixtures():
    """The `Lights` fixtures as (volume, center, long axis) triples, in the model's meters."""
    vertices, faces, owner_name, material = [], [], None, None
    for line in OBJ.read_text(errors="ignore").splitlines():
        if line.startswith("v "):
            vertices.append(tuple(float(c) for c in line.split()[1:4]))
        elif line.startswith("usemtl "):
            material = line.split()[1]
        elif line.startswith("f ") and material == "Lights":
            faces.append([int(t.split("/")[0]) - 1 for t in line.split()[1:]])
    parent = list(range(len(faces)))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    seen = {}
    for i, face in enumerate(faces):
        for v in face:
            if v in seen:
                parent[find(i)] = find(seen[v])
            else:
                seen[v] = i
    groups = collections.defaultdict(list)
    for i in range(len(faces)):
        groups[find(i)].append(i)
    fixtures = []
    for group in groups.values():
        points = [vertices[v] for i in group for v in faces[i]]
        low = [min(p[k] for p in points) for k in range(3)]
        high = [max(p[k] for p in points) for k in range(3)]
        center = tuple((a + b) / 2 for a, b in zip(low, high))
        size = [b - a for a, b in zip(low, high)]
        fixtures.append((math.prod(max(e, 0.01) for e in size), center, size.index(max(size))))
    return fixtures


def door_cells():
    """Every Cell a Door of decor.json's or airlocks.json's fills."""
    cells = set()
    for part in json.loads(DECOR.read_text())["parts"] + json.loads(AIRLOCKS.read_text())["parts"]:
        if part["type"] not in DOORS:
            continue
        x, y, z = (part["anchor"][axis] for axis in "xyz")
        # The anchor is the low corner of the turned footprint.
        width, height, depth = (abs(e) for e in oriented(DOORS[part["type"]], part["orientation"]))
        cells |= {(x + i, y + j, z + k) for i in range(width) for j in range(height) for k in range(depth)}
    return cells


def chamber_cells():
    """Every Cell of an Airlock's chamber, which airlocks.json lights itself."""
    cells = set()
    for chamber in json.loads(AIRLOCKS.read_text())["chambers"]:
        (x0, y0, z0), (x1, y1, z1) = chamber["from"], chamber["to"]
        cells |= {(x, y, z) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1) for z in range(z0, z1 + 1)}
    return cells


def in_cells(point):
    return (point[0] + SEED_SHIFT[0], point[1] + SEED_SHIFT[1], point[2] - GRID_Z + SEED_SHIFT[2])


def mounting(cell, at, long_axis, solid):
    """The orientation that puts the lamp's back against a filled neighbor, as a wall light hangs: its top against
    another when it can (a wall light in the corner under a ceiling), then upright, then its back toward the fixture,
    then its X along the fixture's long axis."""
    toward = [c - a for c, a in zip(at, cell)]
    along = [(1, 0, 0), (0, 1, 0), (0, 0, 1)][long_axis]

    def filled(step):
        return (cell[0] + step[0], cell[1] + step[1], cell[2] + step[2]) in solid

    def preference(o):
        back, top, x = oriented((0, 0, 1), o), oriented((0, 1, 0), o), oriented((1, 0, 0), o)
        return (filled(top), top == (0, 1, 0), sum(a * b for a, b in zip(back, toward)),
                abs(sum(a * b for a, b in zip(x, along))))

    # max keeps the first of equals, so the same hub gives the same orientations.
    return max((o for o in range(24) if filled(oriented((0, 0, 1), o))), key=preference)


def main():
    seed = json.loads(SEED.read_text())
    anchor = lambda p: (p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"])  # noqa: E731
    # The build platforms are outside the hub, and would otherwise draw the unbuilt docking bay's fixtures onto them.
    # The Airlocks light themselves, and the south one's tube reaches out toward the docking bay too. Their Cells are
    # still filled.
    platform_parts = json.loads(PLATFORMS.read_text())["parts"]
    platforms = {anchor(p) for p in platform_parts}
    airlocks = {anchor(p) for p in json.loads(AIRLOCKS.read_text())["parts"]}
    seeded = [p for p in seed["structures"][0]["parts"]["parts"] if p["type"] != "lamp"]
    parts = [p for p in seeded if anchor(p) not in platforms]
    # What a lamp can hang on: a Part of one Cell with a Connection Point on every face. A Part of more Cells (a ramp,
    # the supercomputer) may have its anchor beside a lamp without touching it, so its Cells, as far as they can reach
    # from the anchor in any turn, are off limits instead.
    solid = {anchor(p) for p in parts if p["type"] in SOLID and anchor(p) not in airlocks}
    filled = solid | {
        (x + dx, y + dy, z + dz)
        for p in parts
        if p["type"] not in SOLID or anchor(p) in airlocks
        for x, y, z in [anchor(p)]
        for fx, fy, fz in [FOOTPRINTS.get(p["type"], (1, 1, 1))]
        # A turned Part can reach either way along an axis, so a ramp's box is the same on both sides; the rest are
        # turned 0 in the Seed, so their Cells run up from the anchor.
        for low in [-1 if p["type"] == "hub_ramp" else 0]
        for dx in range(low, fx)
        for dy in range(low, fy)
        for dz in range(low, fz)
    }
    filled |= door_cells() | chamber_cells()
    filled |= {c for p in platform_parts for c in cells_of(p["type"], anchor(p), p["orientation"])}
    kept = []
    for _, center, long_axis in sorted(read_fixtures(), key=lambda f: (-f[0], f[1])):
        if all(math.dist(center, other[0]) >= SPACING for other in kept):
            kept.append((center, long_axis))
    cells, dropped = {}, 0
    for center, long_axis in sorted(kept):
        at = in_cells(center)
        best = None
        base = tuple(round(c) for c in at)
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                for dz in range(-2, 3):
                    cell = (base[0] + dx, base[1] + dy, base[2] + dz)
                    if cell in filled or cell in cells:
                        continue
                    if not any((cell[0] + s[0], cell[1] + s[1], cell[2] + s[2]) in solid for s in FACE_STEPS):
                        continue
                    distance = math.dist(cell, at)
                    if distance <= REACH and (best is None or distance < best[0]):
                        best = (distance, cell)
        if best is None:
            dropped += 1
        else:
            cells[best[1]] = (at, long_axis)
    lights = []
    for cell in sorted(cells):
        at, long_axis = cells[cell]
        lights.append({"anchor": dict(zip("xyz", cell)), "orientation": mounting(cell, at, long_axis, solid), "type": "lamp"})
    lamps = lights
    OUT.write_text(json.dumps({"parts": lights}, indent="\t") + "\n")
    print(f"{len(kept)} fixtures kept, {dropped} outside the hub, {len(lamps)} lamps")


main()
