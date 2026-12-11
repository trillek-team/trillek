"""Writes a Wavefront .obj as a .glb, for the Framework to draw and to build a mesh collider from.

The Framework reads models only as glTF, while some of TEC's are .obj. This copies an .obj's positions, normals, UVs and
faces (fanned into triangles, winding kept) into a .glb with one mesh and no material: a prefab names its texture in
`albedo`. An .obj's V runs up the image and glTF's runs down, so V is flipped.

    python tools/obj-to-glb.py <in.obj> <out.glb>
"""

import json
import struct
import sys


def read_obj(path):
    """Returns the distinct corners, each (position, normal, uv), and the triangles that index them."""
    positions, normals, uvs = [], [], []
    vertices, triangles = {}, []
    with open(path, encoding="utf-8") as obj:
        for line in obj:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == "v":
                positions.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "vn":
                normals.append(tuple(float(v) for v in fields[1:4]))
            elif fields[0] == "vt":
                uvs.append((float(fields[1]), 1.0 - float(fields[2])))
            elif fields[0] == "f":
                corners = []
                for corner in fields[1:]:
                    indices = corner.split("/")
                    if len(indices) != 3 or not all(i.isdigit() for i in indices):
                        sys.exit(f"{path}: corner '{corner}' isn't position/uv/normal, each counted from the start")
                    v, vt, vn = (int(i) - 1 for i in indices)
                    vertex = (positions[v], normals[vn], uvs[vt])
                    corners.append(vertices.setdefault(vertex, len(vertices)))
                for i in range(1, len(corners) - 1):
                    triangles.append((corners[0], corners[i], corners[i + 1]))
    return list(vertices), triangles


def padded(data, fill):
    return data + fill * (-len(data) % 4)


def write_glb(path, vertices, triangles):
    if len(vertices) > 65535:
        sys.exit(f"{path}: {len(vertices)} vertices don't fit 16-bit indices")
    positions = [vertex[0] for vertex in vertices]
    blocks = [
        b"".join(struct.pack("<3f", *p) for p in positions),
        b"".join(struct.pack("<3f", *vertex[1]) for vertex in vertices),
        b"".join(struct.pack("<2f", *vertex[2]) for vertex in vertices),
        b"".join(struct.pack("<3H", *t) for t in triangles),
    ]
    views, offset = [], 0
    for block, target in zip(blocks, (34962, 34962, 34962, 34963)):
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(block), "target": target})
        offset += len(block)
    bin_chunk = padded(b"".join(blocks), b"\0")
    stored = list(struct.iter_unpack("<3f", blocks[0]))
    gltf = {
        "asset": {"version": "2.0", "generator": "tools/obj-to-glb.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3}]}],
        "buffers": [{"byteLength": len(bin_chunk)}],
        "bufferViews": views,
        "accessors": [
            {
                "bufferView": 0,
                "componentType": 5126,
                "count": len(vertices),
                "type": "VEC3",
                "min": [min(p[i] for p in stored) for i in range(3)],
                "max": [max(p[i] for p in stored) for i in range(3)],
            },
            {"bufferView": 1, "componentType": 5126, "count": len(vertices), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": len(vertices), "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": len(triangles) * 3, "type": "SCALAR"},
        ],
    }
    json_chunk = padded(json.dumps(gltf, separators=(",", ":")).encode("utf-8"), b" ")
    total = 12 + 8 + len(json_chunk) + 8 + len(bin_chunk)
    with open(path, "wb") as glb:
        glb.write(struct.pack("<4sII", b"glTF", 2, total))
        glb.write(struct.pack("<I4s", len(json_chunk), b"JSON") + json_chunk)
        glb.write(struct.pack("<I4s", len(bin_chunk), b"BIN\0") + bin_chunk)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: obj-to-glb.py <in.obj> <out.glb>")
    write_glb(sys.argv[2], *read_obj(sys.argv[1]))
