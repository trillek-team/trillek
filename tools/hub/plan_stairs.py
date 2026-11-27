"""Plans the hub's two stairwells: the wedge flights and the blocks under them that the shell leaves out.

    python tools/hub/plan_stairs.py

Writes `stairs.json` beside this file, the Parts `build_hub.js` puts in the Seed with `decor.json`'s. It reads the Seed
for what is already there and stops when a Part would land in a filled Cell. See README.md beside this file.

Each stairwell is a shaft four Cells across (z) with a landing at each end of the climb: an L of floor at the far
(west, for the west shaft) end at y = -2 and y = 4, and a doorway floor at y = 6 at the near end. The shaft's floor is at
y = -6, one lower than the basement hall's old floor, so it meets the supercomputer's floor, which is at y = -5's bottom.
`decor.json`'s `remove_boxes` clear the old floor, landing and flights; this lays the floor and landing again, lower. The flights run
between them in the two lanes of the shaft, one lane a flight, each rising 1 m a Cell (a wedge) with blocks under it:

    A  lane N, from the basement floor west, up to the landing at y = -2 (4 Cells)
    B  lane S, from that landing east, up to the deck's floor at y = 1 (3 Cells)
    C  lane N, from the deck's floor west, up to the landing at y = 4 (3 Cells)
    D  lane S, from that landing east, up to the doorway floor at y = 6 (2 Cells)

The east shaft is the west one mirrored about x = 0.5.
"""

import json

from plan_hub import orientation_taking
from export_blocks import REPO

SEED = REPO / "assets" / "seeds" / "hub.json"
OUT = REPO / "tools" / "hub" / "stairs.json"
DECOR = REPO / "tools" / "hub" / "decor.json"

LANE_N = (-6, -5)
LANE_S = (-4, -3)
BASEMENT_FLOOR = -6
LANDING = -2
SHAFT_X = range(-14, -9)  # west shaft, from its far wall to the hall
# How a flight is laid out in the west shaft: its lane, its first wedge's Cell x and y, the way it rises (-1 toward -x,
# 1 toward +x), how many wedges, and the y the blocks under it start from. A block the Seed has already, such as the
# deck's floor, is left as it is.
FLIGHTS = [
    ("A", LANE_N, -10, -5, -1, 4, BASEMENT_FLOOR + 1),
    ("B", LANE_S, -13, -1, 1, 3, LANDING),
    ("C", LANE_N, -11, 2, -1, 3, 1),
    ("D", LANE_S, -12, 5, 1, 2, 4),
]


def mirrored(x):
    return 1 - x


def build(filled, shell):
    """`shell` maps a Cell to its Part type and orientation in the Seed, for the walls the lowered floor needs."""
    parts = []
    for side in (1, -1):
        def at(x):
            return x if side == 1 else mirrored(x)

        # The floor at the bottom and the landing, and a wall under each shell wall that now has floor beside it.
        for x in SHAFT_X:
            for z in LANE_N + LANE_S:
                parts.append(("hub_floor", (at(x), BASEMENT_FLOOR, z), 0))
                if x == SHAFT_X[0]:
                    parts.append(("hub_floor", (at(x), LANDING, z), 0))
        for x in range(-15, -9):
            for z in range(-7, -1):
                below = shell.get((at(x), BASEMENT_FLOOR + 1, z))
                if below and below[0] == "hub_wall":
                    parts.append(("hub_wall", (at(x), BASEMENT_FLOOR, z), below[1]))

        for _name, lane, x0, y0, rise, count, base in FLIGHTS:
            for step in range(count):
                x, y = x0 + rise * step, y0 + step
                # A wedge rises toward its own +Z.
                orientation = orientation_taking((0, 0, 1), (rise * side, 0, 0))
                for z in lane:
                    parts.append(("wedge", (at(x), y, z), orientation))
                    for support in range(base, y):
                        if (at(x), support, z) not in filled:
                            parts.append(("hub_wall", (at(x), support, z), 0))
    return parts


def main():
    seed = json.loads(SEED.read_text(encoding="utf-8"))
    filled = {(p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"]) for p in seed["structures"][0]["parts"]["parts"]}
    # The Seed may hold the last plan's Parts already; they are what this one replaces, not what is in its way.
    if OUT.exists():
        filled -= {(p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"]) for p in json.loads(OUT.read_text())["parts"]}
    shell = {(p["anchor"]["x"], p["anchor"]["y"], p["anchor"]["z"]): (p["type"], p["orientation"])
             for p in seed["structures"][0]["parts"]["parts"]}
    # The Cells decor.json clears are free, whatever the Seed holds there now.
    for box in json.loads(DECOR.read_text())["remove_boxes"]:
        lo, hi = box["from"], box["to"]
        filled = {c for c in filled if not all(lo[i] <= c[i] <= hi[i] for i in range(3))}
    parts = build(filled, shell)
    cells = [cell for _type, cell, _o in parts]
    if len(set(cells)) != len(cells):
        raise SystemExit("two stair Parts share a Cell")
    clash = [cell for cell in cells if cell in filled]
    if clash:
        raise SystemExit(f"the Seed already fills {clash}")
    lines = [json.dumps({"anchor": {"x": c[0], "y": c[1], "z": c[2]}, "orientation": o, "type": t},
                        separators=(",", ":")) for t, c, o in parts]
    OUT.write_text('{"parts": [\n' + ",\n".join("\t" + line for line in lines) + "\n]}\n", encoding="utf-8", newline="\n")
    print(f"{len(parts)} Parts: {sum(t == 'wedge' for t, _c, _o in parts)} wedges")


if __name__ == "__main__":
    main()
