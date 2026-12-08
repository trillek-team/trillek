"""Plans the hub's Airlocks: two `door_3x3`s with a 4 Cell chamber between them, four Buttons, a Computer and a Drive,
and the Wires that join them, each in the Slot the airlock program expects.

    python tools/hub/plan_airlocks.py

Writes `airlocks.json` beside this file, which `build_hub.js` puts in the Seed with `decor.json`'s Parts and Wires. It
reads the Seed for what is already there and stops when a Part would land in a filled Cell. See README.md beside this
file.

The west and east Airlocks are the cross corridor's last Cells, already walled, ceiled and lit. Every Airlock is laid out
the same way along its way out:

- **The Doors**: the outer one in the opening's Cell, the inner one 5 Cells in, so the 4 Cells between are the chamber.
  The hub's Doors are unwired and open to a Player's Use; these two are Run by the Computer.
- **The Buttons**, at y = floor + 2, on the passage's side wall toward the hub's middle, each in the lane Cell beside
  its Door: outside the outer Door (on the side wall's end face, above the walkway's railing), the chamber side of the
  outer Door, the chamber side of the inner Door, and the hub side of the inner Door.
- **The Computer** takes the place of the side wall's floor-level block by the inner Door, on the hub side, and **the
  Drive** stands on the floor against it, under the hub-side Button, holding the `airlock` Disk.
- **The Slots**: the Drive 0, the outer Door 1, the inner Door 2, then the Buttons in the order above, 3 to 6.
- **Two lamps** light the chamber, one at each end in the ceiling corner of the wall across from the Buttons, so the
  Buttons' wall stays clear. `plan_lights.py` puts none of its own in a chamber, which `airlocks.json` lists.
"""

import json

from plan_platforms import cells_of, footprint, spin_taking
from export_blocks import REPO

SEED = REPO / "assets" / "seeds" / "hub.json"
OUT = REPO / "tools" / "hub" / "airlocks.json"

CHAMBER = 4
DISK = "airlock"
# The Part types the planned Parts may replace in the Seed: the side wall's block the Computer stands in.
REPLACEABLE = {"hub_wall"}

# Each Airlock: the way out, the outer Door's Cell along it, the Cell across of the side wall the Buttons go on and the
# way from it into the passage, and the y of the passage's floor. The passage is the 3 lanes beside the wall.
AIRLOCKS = [
    ("west", (-1, 0, 0), -14, 36, 1, 1),
    ("east", (1, 0, 0), 15, 36, 1, 1),
]


def plan_airlock(out, outer, wall, inward, floor_y):
    """The Airlock's Parts as (type, anchor, orientation), its Wires as (device, computer, slot), its Drive's Cell and its
    chamber's low and high Cells."""
    sign = out[0] + out[2]
    inner = outer - sign * (CHAMBER + 1)
    lane = wall + inward

    def cell(along, across, y):
        return (along, y, across) if out[0] else (across, y, along)

    def toward(along, across):
        """The unit step along the grid from the Cell at (0, 0) to (along, across), on one axis."""
        return cell(along, across, 0)

    # A Door is as wide as the passage, the low corner of its turned footprint its anchor.
    door_orientation = 1 if out[0] else 0
    lanes = sorted(lane + inward * i for i in range(3))
    y = floor_y + 1
    doors = [cell(along, lanes[0], y) for along in (outer, inner)]
    # A Button's back, the plate's side, is against the wall: the side wall's end face outside, the side wall inside.
    button_y = floor_y + 2
    outside = (cell(outer + sign, wall, button_y), toward(-sign, 0))
    beside = [(cell(along, lane, button_y), toward(0, -inward)) for along in (outer - sign, inner + sign, inner - sign)]
    buttons = [outside, *beside]
    computer = cell(inner - sign, wall, y)
    drive = cell(inner - sign, lane, y)

    parts = [("door_3x3", d, door_orientation) for d in doors]
    parts += [("button", b, spin_taking([((0, 0, 1), back)])) for b, back in buttons]
    parts += [("computer", computer, 0), ("drive", drive, 0)]
    # The lamps: upright, their backs against the far wall, their tops against the ceiling.
    far_lane = lane + inward * 2
    ends = (outer - sign, inner + sign)
    parts += [("lamp", cell(along, far_lane, floor_y + 3), spin_taking([((0, 0, 1), toward(0, inward))])) for along in ends]
    devices = [drive, *doors, *(b for b, _ in buttons)]
    wires = [(device, computer, slot) for slot, device in enumerate(devices)]
    corners = [cell(along, across, height) for along, across, height in ((ends[0], lane, y), (ends[1], far_lane, floor_y + 3))]
    chamber = tuple(tuple(f(c[i] for c in corners) for i in range(3)) for f in (min, max))
    return parts, wires, drive, chamber


def anchor_of(part):
    return tuple(part["anchor"][axis] for axis in "xyz")


def main():
    seed = json.loads(SEED.read_text(encoding="utf-8"))
    seeded = seed["structures"][0]["parts"]["parts"]
    # The Seed may hold the last plan's Parts already; they are what this one replaces, not what is in its way.
    previous = {anchor_of(p) for p in json.loads(OUT.read_text())["parts"]} if OUT.exists() else set()
    filled = {}
    for p in seeded:
        # Lamps are planned after the Airlocks (plan_lights.py), so they are never in the way.
        if anchor_of(p) in previous or p["type"] == "lamp":
            continue
        for c in cells_of(p["type"], anchor_of(p), p["orientation"]):
            filled[c] = p["type"]

    parts, wires, drives, chambers = [], [], [], []
    for _name, out, outer, wall, inward, floor_y in AIRLOCKS:
        airlock_parts, airlock_wires, drive, chamber = plan_airlock(out, outer, wall, inward, floor_y)
        parts += airlock_parts
        wires += airlock_wires
        drives.append(drive)
        chambers.append(chamber)

    cells = {}
    for part_type, anchor, orientation in parts:
        for c in cells_of(part_type, anchor, orientation):
            if c in cells:
                raise SystemExit(f"{part_type} at {anchor} and {cells[c]} share {c}")
            cells[c] = (part_type, anchor)
            # A one-Cell Part may take a wall block's place; anything else in its way is a mistake in the plan.
            replaces = footprint(part_type, orientation) == (1, 1, 1) and filled.get(c) in REPLACEABLE
            if c in filled and not replaces:
                raise SystemExit(f"{part_type} at {anchor} lands on the Seed's {filled[c]} at {c}")

    def xyz(c):
        return dict(zip("xyz", c))

    lines = {
        "parts": [json.dumps({"anchor": xyz(c), "orientation": o, "type": t}, separators=(",", ":")) for t, c, o in parts],
        "wires": [json.dumps({"device": list(d), "computer": list(c), "slot": s}, separators=(",", ":")) for d, c, s in wires],
        "part_states": [json.dumps({"anchor": xyz(d), "state": {"disk": DISK}}, separators=(",", ":")) for d in drives],
        "chambers": [json.dumps({"from": list(low), "to": list(high)}, separators=(",", ":")) for low, high in chambers],
    }
    body = ",\n".join(f'"{key}": [\n' + ",\n".join("\t" + line for line in values) + "\n]" for key, values in lines.items())
    OUT.write_text("{" + body + "}\n", encoding="utf-8", newline="\n")
    print(f"{len(AIRLOCKS)} Airlocks: {len(parts)} Parts, {len(wires)} Wires")


if __name__ == "__main__":
    main()
