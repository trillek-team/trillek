"""Writes the triangles of a Wavefront .obj as a .glb, for a mesh collider.

The Framework's mesh colliders read only glTF (its physics README, "Mesh colliders"), while some Part meshes are .obj.
This copies an .obj's positions and faces (fanned into triangles, winding kept) into a .glb with one mesh and nothing
else: no normals, UVs or materials, since a collider needs none.

    python tools/obj-to-glb.py assets/models/parts/wedge.obj assets/models/parts/wedge.glb
"""

import json
import struct
import sys


def read_obj(path):
    positions, triangles = [], []
    with open(path, encoding="utf-8") as obj:
        for line in obj:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == "v":
                positions.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "f":
                corners = [int(corner.split("/")[0]) - 1 for corner in fields[1:]]
                for i in range(1, len(corners) - 1):
                    triangles.append((corners[0], corners[i], corners[i + 1]))
    return positions, triangles


def padded(data, fill):
    return data + fill * (-len(data) % 4)


def write_glb(path, positions, triangles):
    vertex_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    index_bytes = padded(b"".join(struct.pack("<3H", *t) for t in triangles), b"\0")
    gltf = {
        "asset": {"version": "2.0", "generator": "tools/obj-to-glb.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
        "buffers": [{"byteLength": len(vertex_bytes) + len(index_bytes)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(vertex_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": len(vertex_bytes), "byteLength": len(triangles) * 6, "target": 34963},
        ],
        "accessors": [
            {
                "bufferView": 0,
                "componentType": 5126,
                "count": len(positions),
                "type": "VEC3",
                "min": [min(p[i] for p in positions) for i in range(3)],
                "max": [max(p[i] for p in positions) for i in range(3)],
            },
            {"bufferView": 1, "componentType": 5123, "count": len(triangles) * 3, "type": "SCALAR"},
        ],
    }
    json_chunk = padded(json.dumps(gltf, separators=(",", ":")).encode("utf-8"), b" ")
    bin_chunk = vertex_bytes + index_bytes
    total = 12 + 8 + len(json_chunk) + 8 + len(bin_chunk)
    with open(path, "wb") as glb:
        glb.write(struct.pack("<4sII", b"glTF", 2, total))
        glb.write(struct.pack("<I4s", len(json_chunk), b"JSON") + json_chunk)
        glb.write(struct.pack("<I4s", len(bin_chunk), b"BIN\0") + bin_chunk)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: obj-to-glb.py <in.obj> <out.glb>")
    write_glb(sys.argv[2], *read_obj(sys.argv[1]))
