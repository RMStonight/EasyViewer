#!/usr/bin/env python3
"""Independently inspect an exported F02 GLB in glTF coordinates and metres."""
import argparse
import itertools
import json
import math
import struct
import sys
from pathlib import Path


def require(ok, message):
    if not ok:
        raise ValueError(message)


def item(records, index):
    require(type(index) is int and 0 <= index < len(records), "invalid reference")
    return records[index]


def read_glb(path):
    data = path.read_bytes()
    magic, version, length, size, tag = struct.unpack_from("<4sIII4s", data)
    require((magic, version, length) == (b"glTF", 2, len(data)), "bad GLB header")
    require(tag == b"JSON" and size % 4 == 0, "missing JSON chunk")
    root = json.loads(data[20:20 + size])
    require(root["asset"]["version"] == "2.0", "bad asset version")
    bin_length, tag = struct.unpack_from("<I4s", data, 20 + size)
    binary = data[28 + size:]
    require(tag == b"BIN\0" and len(binary) == bin_length and bin_length % 4 == 0, "bad BIN")
    buffer, = root["buffers"]
    require("uri" not in buffer and 0 <= bin_length - buffer["byteLength"] <= 3, "external buffer")
    require(not root.get("images") and not root.get("extensionsRequired"), "unexpected resources")
    return root, binary


def local_matrix(node):
    if "matrix" in node:
        require(not {"translation", "scale", "rotation"}.intersection(node), "matrix and TRS")
        m = node["matrix"]
        require(len(m) == 16 and m[3::4] == [0, 0, 0, 1], "non-affine matrix")
        return [m[row::4] for row in range(4)]  # Column-major storage.
    tx, ty, tz = node.get("translation", (0, 0, 0))
    sx, sy, sz = node.get("scale", (1, 1, 1))
    x, y, z, w = node.get("rotation", (0, 0, 0, 1))
    require(abs(x*x + y*y + z*z + w*w - 1) < 1e-5, "bad quaternion")
    return [
        [(1 - 2*(y*y + z*z))*sx, 2*(x*y - w*z)*sy, 2*(x*z + w*y)*sz, tx],
        [2*(x*y + w*z)*sx, (1 - 2*(x*x + z*z))*sy, 2*(y*z - w*x)*sz, ty],
        [2*(x*z - w*y)*sx, 2*(y*z + w*x)*sy, (1 - 2*(x*x + y*y))*sz, tz],
        [0, 0, 0, 1],
    ]


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def close(a, b, tolerance=1e-4):
    return len(a) == len(b) and all(abs(x-y) <= tolerance for x, y in zip(a, b))


def bounds(points):
    return tuple(min(axis) for axis in zip(*points)), tuple(max(axis) for axis in zip(*points))


def decode(root, binary, index, positions):
    spec = item(root["accessors"], index)
    view = item(root["bufferViews"], spec["bufferView"])
    require(view["buffer"] == 0 and "sparse" not in spec, "unsupported accessor")
    expected = ("VEC3", 5126) if positions else ("SCALAR", 5125)
    require((spec["type"], spec["componentType"]) == expected, "unexpected accessor type")
    fmt = struct.Struct("<fff" if positions else "<I")
    stride = view.get("byteStride", fmt.size)
    count = spec["count"]
    base, offset = view.get("byteOffset", 0), spec.get("byteOffset", 0)
    require(min(base, offset) >= 0 and count > 0 and stride >= fmt.size, "bad accessor size")
    require(offset + stride*(count-1) + fmt.size <= view["byteLength"]
            and base + view["byteLength"] <= len(binary), "accessor out of bounds")
    values = [fmt.unpack_from(binary, base + offset + i*stride) for i in range(count)]
    if positions:
        require(all(math.isfinite(v) for p in values for v in p), "non-finite vertex")
        lo, hi = bounds(values)
        require(close(lo, spec["min"]) and close(hi, spec["max"]), "incorrect accessor bounds")
    return values


def instances(root, binary):
    visited = set()
    parts = []

    def visit(index, parent, path):
        node = item(root["nodes"], index)
        require(index not in visited and len(path) < 128, "node cycle or duplicate")
        visited.add(index)
        path = path + (index,)
        local = local_matrix(node)
        world = [[dot(row, col) for col in zip(*local)] for row in parent]
        if "mesh" not in node:
            require(node.get("children"), "empty branch")
            for child in node["children"]:
                visit(child, world, path)
            return
        require(not node.get("children"), "expected a mesh leaf")
        mesh = item(root["meshes"], node["mesh"])
        vertices, colors = [], set()
        for prim in mesh["primitives"]:
            require(prim.get("mode", 4) == 4, "expected triangle list")
            points = decode(root, binary, prim["attributes"]["POSITION"], True)
            indices = decode(root, binary, prim["indices"], False)
            require(len(indices) % 3 == 0, "invalid triangle count")
            for (i,) in indices:
                v = item(points, i) + (1,)
                vertices.append(tuple(dot(row, v) for row in world[:3]))
            mat = item(root["materials"], prim["material"])
            colors.add(tuple(mat["pbrMetallicRoughness"]["baseColorFactor"]))
        require(len(colors) == 1 and vertices, "missing or mixed base color")
        lo, hi = bounds(vertices)
        center = tuple((a+b)/2 for a, b in zip(lo, hi))
        parts.append((center, path, node["mesh"], vertices, colors.pop()))

    scene = item(root["scenes"], root.get("scene", 0))
    for index in scene["nodes"]:
        visit(index, local_matrix({}), ())
    require(len(visited) == len(root["nodes"]) and len(parts) == 3, "expected three reachable leaves")
    return sorted(parts, key=lambda p: (p[0][1], -p[0][2]))


def check_box(vertices, center, lo, hi):
    actual_lo, actual_hi = bounds(vertices)
    require(close(lo, actual_lo) and close(hi, actual_hi), "incorrect world extent")
    for corner in itertools.product(*zip(lo, hi)):
        require(any(close(corner, v) for v in vertices), "missing world corner")
    for a, b, c in zip(vertices[0::3], vertices[1::3], vertices[2::3]):
        u = [y-x for x, y in zip(a, b)]
        v = [y-x for x, y in zip(a, c)]
        normal = [u[i]*v[j] - u[j]*v[i] for i, j in ((1, 2), (2, 0), (0, 1))]
        require(dot(normal, [x-y for x, y in zip(a, center)]) > 0, "reversed or collapsed triangle")


def linear(channel):
    return channel/12.92 if channel <= .04045 else ((channel + .055)/1.055)**2.4


def check(path):
    parts = instances(*read_glb(path))
    base, low, high = parts
    require(len(base[1]) >= 2 and len(low[1]) == len(base[1]) + 1
            and low[1][:-1] == high[1][:-1] and low[1][:-2] == base[1][:-1], "lost subassembly")
    require(low[2] == high[2] != base[2], "expected repeated block mesh")
    # Independent references from fixtures/README.md and STEP COLOUR_RGB.
    expected = [
        ((0, 0, -.100), (.160, .006, 0), (.89, .45, .12)),
        ((.090, .016, -.040), (.110, .028, -.010), (.05, .58, .63)),
        ((.090, .016, -.085), (.110, .028, -.055), (.05, .58, .63)),
    ]
    for (center, indices, mesh, vertices, rgba), (lo, hi, srgb) in zip(parts, expected):
        check_box(vertices, center, lo, hi)
        require(close(rgba, tuple(map(linear, srgb)) + (1.,)), "wrong linear RGB or transparency")
        print("node", indices, "mesh", mesh, "center (m)", tuple(round(x, 8) for x in center),
              "triangles", len(vertices)//3, "RGBA", tuple(round(x, 5) for x in rgba))
    lo, hi = bounds([p for part in parts for p in part[3]])
    print("F02 GLB OK. World bounds (m)", tuple(round(x, 8) for x in lo), tuple(round(x, 8) for x in hi))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    try:
        check(parser.parse_args().path)
    except (OSError, KeyError, TypeError, ValueError, OverflowError, AttributeError, struct.error) as exc:
        print("F02 GLB check failed", exc, file=sys.stderr)
        sys.exit(1)
