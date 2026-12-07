"""Writes the Button's plate, `button.glb` in `assets/models/parts/`: a flat box, SIZE m square and DEPTH m thick,
centered on the Cell's back face (+Z) with its back flush against it. It needs none of the hub's art.

    python tools/hub/export_button.py

See README.md beside this file. The prefab draws the plate in its own light green; the mesh carries no color.
"""

import sys
from pathlib import Path

# export_blocks.py holds the writing the hub tools share.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_blocks as blocks  # noqa: E402

SIZE = 0.4
DEPTH = 0.04


def plate():
    """The box's twelve triangles, wound counterclockwise seen from outside."""
    half = SIZE / 2
    low = (-half, -half, 0.5 - DEPTH)
    high = (half, half, 0.5)

    def corner(x, y, z):
        return (low[0] if x == 0 else high[0], low[1] if y == 0 else high[1], low[2] if z == 0 else high[2])

    # Each face: its four corners (as 0/1 per axis) counterclockwise seen from outside.
    faces = [
        [(0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)],  # +Z, against the Cell's face
        [(1, 0, 0), (0, 0, 0), (0, 1, 0), (1, 1, 0)],  # -Z, the face a Player sees
        [(1, 0, 1), (1, 0, 0), (1, 1, 0), (1, 1, 1)],  # +X
        [(0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)],  # -X
        [(0, 1, 1), (1, 1, 1), (1, 1, 0), (0, 1, 0)],  # +Y
        [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)],  # -Y
    ]
    uvs = [(0.0, 0.0)] * 3
    triangles = []
    for face in faces:
        a, b, c, d = (corner(*bits) for bits in face)
        triangles.append(([a, b, c], uvs))
        triangles.append(([a, c, d], uvs))
    return triangles


def main():
    blocks.write_glb(blocks.OUT / "button.glb", "button", plate())
    print(f"button: {SIZE} m square, {DEPTH} m thick, against the Cell's back face")


if __name__ == "__main__":
    main()
