"""Plans the hub's build: turns the plates of hub.obj's shell into Parts, and the Parts into the recording
build_hub.js replays in a running game.

    python tools/hub/plan_hub.py

See README.md beside this file for what it needs and writes.
"""

import json
import math
from collections import Counter, defaultdict
from dataclasses import dataclass

from export_blocks import HUB, REPO, connected_tiles, read_triangles

OUT = REPO / "tools" / "hub" / "hub_build.json"
PARTS = REPO / "assets" / "prefabs" / "parts"
AVATAR = REPO / "assets" / "prefabs" / "avatar.json"

# The hub's shell. Every other object is decor, exported as meshes for later (see the README).
SHELL = [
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
]

# The Part type each plate material becomes, and the side of that Part its plate is on.
BLOCK_OF = {
    "GroundPanel1": "hub_floor",
    "GroundPanel2": "hub_floor",
    "GroundPanel2Blue": "hub_floor_marked",
    "Front_panel": "hub_wall",
    "CreamyPaint": "hub_ceiling",
    "Dark_panel": "hub_ceiling",
}
PLATE_SIDE = {
    "hub_floor": (0, 1, 0),
    "hub_floor_marked": (0, 1, 0),
    "hub_wall": (0, 0, -1),
    "hub_ceiling": (0, -1, 0),
}

# Cell (x, y, z) is centered at (x, y, z + 0.8) in hub.obj.
GRID_Z = 0.8
# The main deck's walking surface, in Cells: the top of the Cells at y = 0.
DECK_SURFACE = 0.5
# These rooms' plates sit half a Cell off the grid along z; they snap back toward the corridor they open on.
SNAP_BACK_Z = {"FloorLvl1SleepingRoom_Cube.024", "SleepingRoom_Cube.014"}

# The LVL0 room: 12 x 12 Cells of floor, a Cell below the deck once snapped, with ramps where the originals were.
LVL0_FLOOR = -1
LVL0_LOW, LVL0_HIGH = (-8, -3), (3, 8)
ROOT = (-3, LVL0_FLOOR, 2)
# Each rim's ramps: the way they rise, the lowest Cell of the first, the step to the next, and how many.
RIMS = [
    ((0, 0, -1), (-5, 0, -3), (1, 0, 0), 6),
    ((0, 0, 1), (-5, 0, 7), (1, 0, 0), 6),
    ((-1, 0, 0), (-8, 0, 1), (0, 0, 1), 4),
    ((1, 0, 0), (2, 0, 1), (0, 0, 1), 4),
]

# The kinds of plate, in the order they win a Cell two of them want.
KINDS = ["floor", "ceiling", "wall"]

FACES = {
    "top": (0, 1, 0),
    "bottom": (0, -1, 0),
    "right": (1, 0, 0),
    "left": (-1, 0, 0),
    "front": (0, 0, -1),
    "back": (0, 0, 1),
}

# How far from the Avatar's eye the recording places, short of its Interaction Range.
RANGE_MARGIN = 1.0
# How far from the next Part the Avatar may stand, in Cells, and how far above a Cell's floor its feet hover.
STAND_REACH = 4
HOVER = 0.05


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def scaled(a, k):
    return tuple(x * k for x in a)


# Part types and orientations, as src/building/orientation.cpp has them


def turned(vector, axis, quarter_turns):
    """`vector` turned counterclockwise about the unit `axis`."""
    for _ in range(quarter_turns % 4):
        along = dot(vector, axis)
        x, y, z = vector
        ax, ay, az = axis
        crossed = (ay * z - az * y, az * x - ax * z, ax * y - ay * x)
        vector = tuple(c + a * along for c, a in zip(crossed, axis))
    return vector


# The six ways a Part's top can face, in orientation order, each with the turn that takes +Y there.
TOPS = [
    ((0, 1, 0), (0, 1, 0), 0),
    ((0, -1, 0), (1, 0, 0), 2),
    ((1, 0, 0), (0, 0, 1), 3),
    ((-1, 0, 0), (0, 0, 1), 1),
    ((0, 0, 1), (1, 0, 0), 1),
    ((0, 0, -1), (1, 0, 0), 3),
]


def oriented(vector, orientation):
    top, axis, turns = TOPS[orientation // 4]
    return turned(turned(vector, axis, turns), top, orientation % 4)


def orientation_taking(source, target):
    """The first orientation that turns `source` to face `target`."""
    return next(o for o in range(24) if oriented(source, o) == target)


def load_part_type(name):
    part = json.loads((PARTS / f"{name}.json").read_text(encoding="utf-8"))["components"]["part"]
    footprint = tuple(part["footprint"])
    points = []
    for point in part["connection_points"]:
        if isinstance(point, str):
            direction = FACES[point]
            points.append((tuple(d * f / 2 for d, f in zip(direction, footprint)), direction))
        else:
            points.append((tuple(point["position"]), tuple(int(d) for d in point["direction"])))
    return footprint, points


TYPES = {name: load_part_type(name) for name in ["root", "hub_ramp", *PLATE_SIDE]}


@dataclass(frozen=True)
class Part:
    type: str
    anchor: tuple
    orientation: int

    def footprint(self):
        return tuple(abs(c) for c in oriented(TYPES[self.type][0], self.orientation))

    def cells(self):
        size = self.footprint()
        return [add(self.anchor, (x, y, z)) for x in range(size[0]) for y in range(size[1]) for z in range(size[2])]

    def center(self):
        return tuple(a + (f - 1) / 2 for a, f in zip(self.anchor, self.footprint()))

    def points(self):
        """Each Connection Point's position in the grid and the way it faces."""
        center = self.center()
        return [
            (add(center, oriented(position, self.orientation)), oriented(direction, self.orientation))
            for position, direction in TYPES[self.type][1]
        ]


# Reading the shell's plates


@dataclass(frozen=True)
class Plate:
    object: str
    kind: str
    block: str
    facing: tuple
    cell: tuple


def facing_of(corners, low, high):
    """The way a plate faces: along its thin axis, toward the end its bevel narrows to. None for a slanted plate or
    anything that isn't a 1 m tile."""
    size = sub(high, low)
    axis = min(range(3), key=lambda i: size[i])
    others = [i for i in range(3) if i != axis]
    if not (0.005 < size[axis] < 0.1 and all(0.9 < size[i] < 1.1 for i in others)):
        return None

    def width(at):
        end = [corner for corner in corners if abs(corner[axis] - at) < 1e-3]
        return sum(max(c[i] for c in end) - min(c[i] for c in end) for i in others)

    narrower = width(low[axis]) - width(high[axis])
    if abs(narrower) < 1e-3:
        return None
    return tuple((1 if narrower > 0 else -1) if i == axis else 0 for i in range(3))


def off_grid(value):
    """Whether `value`, in Cells, is nearer halfway between grid lines than on one."""
    return abs(value - round(value)) > 0.25 + 1e-6


def snapped_plate(name, block, facing, low, high):
    axis = next(i for i in range(3) if facing[i])
    center = list((a + b) / 2 for a, b in zip(low, high))
    center[axis] = high[axis] if facing[axis] > 0 else low[axis]
    center[2] -= GRID_Z
    kind = "wall" if axis != 1 else ("floor" if facing[1] > 0 else "ceiling")

    if name in SNAP_BACK_Z and off_grid(center[2] if axis != 2 else center[2] - 0.5):
        center[2] -= 0.5
    # Where the plate's surface is along its axis, in halves of a Cell; the block is the Cell behind it.
    surface = round((center[axis]) * 2) / 2
    if off_grid(surface - 0.5):
        if kind == "wall":
            # Back, out of its room, which keeps its size.
            surface -= 0.5 * facing[axis]
        else:
            # Away from the main deck, so no level loses height.
            surface += 0.5 if surface > DECK_SURFACE else -0.5
    center[axis] = surface - 0.5 * facing[axis]
    return Plate(name, kind, block, facing, tuple(round(c) for c in center))


def read_plates():
    wanted = {(name, material) for name in SHELL for material in BLOCK_OF}
    positions, triangles = read_triangles(HUB / "hub.obj", wanted)
    plates, skipped = [], Counter()
    for name, material in sorted(wanted):
        for tile in connected_tiles(triangles[(name, material)]):
            corners = [positions[vertex] for vertex in {v for triangle in tile for v in triangle}]
            low = [min(c[i] for c in corners) for i in range(3)]
            high = [max(c[i] for c in corners) for i in range(3)]
            facing = facing_of(corners, low, high)
            if facing is None:
                size = sorted(round(h - l, 1) for h, l in zip(high, low))
                # Only whole tiles are worth reporting: a chamfer, or a plate seen from one side.
                if size[1] >= 0.9:
                    skipped[(name, material, "slanted" if size[0] >= 0.1 else "not a beveled tile")] += 1
                continue
            plates.append(snapped_plate(name, BLOCK_OF[material], facing, low, high))
    plates.sort(key=lambda p: (KINDS.index(p.kind), p.object, p.cell, p.facing, p.block))
    return plates, skipped


# Turning plates into Parts


def choose_parts(plates):
    """The Parts the plates become, by the Cell each fills; why each other plate was dropped; and how many blocks were
    added in corners."""
    dropped = []
    cells = {}

    def take(part):
        for cell in part.cells():
            cells[cell] = part

    take(Part("root", ROOT, 0))
    for rise, first, step, count in RIMS:
        for i in range(count):
            # A ramp rises toward its own +Z.
            take(Part("hub_ramp", add(first, scaled(step, i)), orientation_taking((0, 0, 1), rise)))

    walls = {(plate.facing, plate.cell) for plate in plates if plate.kind == "wall"}
    for plate in plates:
        if plate.kind == "wall" and sum(plate.facing) > 0:
            # The same boundary seen from the other side is the plate behind this one's block, facing back.
            behind = (scaled(plate.facing, -1), add(plate.cell, plate.facing))
            if behind in walls:
                dropped.append((plate, "partition: the block on its +x or +z side stands for both faces"))
                continue
        if plate.cell in cells:
            dropped.append((plate, f"overlap: {cells[plate.cell].type} already fills its Cell"))
            continue
        take(Part(plate.block, plate.cell, orientation_taking(PLATE_SIDE[plate.block], plate.facing)))

    # A wall's block is behind its room's edge, so it meets the room's floor and ceiling only corner to corner, where
    # nothing joins. A block in the corner, under the wall or over it, joins them.
    kinds = {plate.cell: plate.kind for plate in plates if plate.kind != "wall"}
    corners = 0
    for plate in plates:
        if plate.kind != "wall" or cells.get(plate.cell, cells[ROOT]).type != "hub_wall":
            continue
        for step, kind in (((0, -1, 0), "floor"), ((0, 1, 0), "ceiling")):
            corner = add(plate.cell, step)
            if corner not in cells and kinds.get(add(corner, plate.facing)) == kind:
                take(Part("hub_wall", corner, orientation_taking(PLATE_SIDE["hub_wall"], plate.facing)))
                corners += 1
    return cells, dropped, corners


def joints(part, cells):
    """Each Part joined to `part` where Connection Points meet: the Part, its face, and which of `part`'s points."""
    found = []
    for index, (position, direction) in enumerate(part.points()):
        beyond = add(position, scaled(direction, 0.5))
        other = cells.get(tuple(round(c) for c in beyond))
        if other is None or other == part:
            continue
        for at, facing in other.points():
            if max(abs(a - b) for a, b in zip(at, position)) < 1e-3 and facing == scaled(direction, -1):
                found.append((other, facing, index))
                break
    return found


def connected(cells):
    root = cells[ROOT]
    reached, queue = {root}, [root]
    for part in queue:
        for other, _, _ in joints(part, cells):
            if other not in reached:
                reached.add(other)
                queue.append(other)
    return reached


# Recording the build


def record(parts, cells):
    """The steps that build `parts`, each placed on one already there from a place to stand within range of it."""
    body = json.loads(AVATAR.read_text(encoding="utf-8"))["components"]["interaction_range"]
    reach = body["distance"] - RANGE_MARGIN
    ground = min(cell[1] for part in parts for cell in part.cells())

    def eye(stand):
        return add(stand, (0, body["eye_height"] + HOVER - 0.5, 0))

    def distance(point, part):
        half = scaled(part.footprint(), 0.5)
        return math.dist(point, tuple(min(max(p, c - h), c + h) for p, c, h in zip(point, part.center(), half)))

    def free(stand):
        return stand[1] >= ground and stand not in cells and add(stand, (0, 1, 0)) not in cells

    # A frontier Part maps to the placed Part it goes on. A ramp holds nothing up.
    root = cells[ROOT]
    placed, frontier = {root}, {}

    def open_frontier(part):
        for other, _, _ in joints(part, cells):
            if part.type != "hub_ramp" and other not in placed and other not in frontier:
                _, face, index = next(j for j in joints(other, cells) if j[0] == part)
                frontier[other] = (part, face, index)

    def key(part):
        return (part.anchor, part.type)

    steps = []
    stand = add(ROOT, (0, 1, 3))
    steps.append({"stand": stand})
    steps.append({"root": ROOT})
    open_frontier(root)
    last = root
    while frontier:
        reachable = [p for p, (onto, _, _) in frontier.items() if distance(eye(stand), onto) <= reach]
        if not reachable:
            nearest = min(frontier, key=lambda p: (math.dist(p.center(), eye(stand)), key(p)))
            onto = frontier[nearest][0]
            waiting = [p for p in frontier if math.dist(p.center(), nearest.center()) < 2 * reach]
            around = range(-STAND_REACH, STAND_REACH + 1)
            base = nearest.anchor
            stands = [add(base, (x, y, z)) for x in around for y in around for z in around]
            stands = [s for s in stands if free(s) and distance(eye(s), onto) <= reach / 2]
            if not stands:
                raise SystemExit(f"nowhere to stand to place {nearest}")
            stand = max(stands, key=lambda s: (sum(math.dist(p.center(), eye(s)) <= reach for p in waiting), s))
            steps.append({"stand": stand})
            continue
        part = min(reachable, key=lambda p: (round(math.dist(p.center(), last.center()), 3), key(p)))
        onto, face, index = frontier.pop(part)
        face = next(name for name, normal in FACES.items() if normal == face)
        steps.append({"place": part, "on": onto.anchor, "face": face.capitalize(), "point": index})
        placed.add(part)
        open_frontier(part)
        last = part
    return steps


def step_line(step, origin):
    """One step as its line of the recording. Stands and the Root Part are in the world, Parts in the grid."""

    def world(cell):
        return [round(c - r + o, 3) for c, r, o in zip(cell, ROOT, origin)]

    def grid(cell):
        return list(sub(cell, ROOT))

    if "stand" in step:
        x, y, z = world(step["stand"])
        return {"stand": [x, round(y - 0.5 + HOVER, 3), z]}
    if "root" in step:
        x, y, z = world(step["root"])
        return {"root": [x, y - 0.5, z]}
    part = step["place"]
    return {
        "type": part.type,
        "at": grid(part.anchor),
        "orientation": part.orientation,
        "on": grid(step["on"]),
        "face": step["face"],
        "point": step["point"],
        "center": [round(c, 3) for c in world(part.center())],
    }


def report(parts, dropped, corners, loose, skipped, steps):
    print(f"{len(parts)} Parts from {sum('stand' in s for s in steps)} stands")
    for name, count in sorted(Counter(part.type for part in parts).items()):
        print(f"  {name}: {count}")
    print(f"Blocks added in corners, to join walls to floors and ceilings: {corners}")
    print("Plates skipped (chamfers and other plates that aren't a Cell's face):")
    for (name, material, why), count in sorted(skipped.items()):
        print(f"  {count} {name} {material}: {why}")
    print(f"Plates dropped: {len(dropped)}")
    groups = defaultdict(list)
    for plate, why in dropped:
        groups[(plate.object, plate.kind, plate.facing, why)].append(sub(plate.cell, ROOT))
    for (name, kind, facing, why), found in sorted(groups.items()):
        print(f"  {len(found)} {name} {kind} facing {facing}: {why}")
        print(f"    {' '.join('%d,%d,%d' % cell for cell in sorted(found))}")
    print(f"Parts dropped, not connected to the Root Part: {len(loose)}")
    for part in sorted(loose, key=lambda p: (p.anchor, p.type)):
        print(f"  {part.type} {sub(part.anchor, ROOT)}")


def main():
    plates, skipped = read_plates()
    cells, dropped, corners = choose_parts(plates)
    kept = connected(cells)
    loose = {part for part in cells.values() if part not in kept}
    cells = {cell: part for cell, part in cells.items() if part in kept}
    steps = record(kept, cells)
    if sum("place" in step for step in steps) + 1 != len(kept):
        raise SystemExit("the recording doesn't place every Part")
    # The grid's origin is the center of the Root Part's Cell, lifted so the lowest Cell stands on the ground.
    lowest = min(cell[1] for cell in cells)
    origin = (0, ROOT[1] - lowest + 0.5, 0)
    lines = [json.dumps(step_line(step, origin)) for step in steps]
    OUT.write_text("[\n" + ",\n".join(lines) + "\n]\n", encoding="utf-8", newline="\n")
    report(kept, dropped, corners, loose, skipped, steps)


if __name__ == "__main__":
    main()
