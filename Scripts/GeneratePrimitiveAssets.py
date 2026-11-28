"""Rebuild the checked-in v1 static mesh primitives for libeEngine."""

import math
import struct
from pathlib import Path


PRIMITIVE_GUIDS = {
    "Box": "149344ad-a87f-45c9-bdf5-56beae41e9f6",
    "Sphere": "6817a6ba-433f-498b-92cf-97ea454fc1dd",
    "Plane": "4eefa7e1-241d-4041-9933-1c2694855894",
}


def write_mesh(directory, name, vertices, indices):
    metadata = directory / (name + ".libeasset.meta")
    try:
        with metadata.open("x", encoding="utf-8", newline="\n") as output:
            output.write(f"version = 1\nguid = {PRIMITIVE_GUIDS[name]}\ntype = StaticMesh\n")
    except FileExistsError:
        # Rebuilding the geometry keeps the authored metadata.
        pass

    with (directory / (name + ".libeasset")).open("wb") as output:
        output.write(struct.pack("<4s4sIII", b"LIBE", b"MESH", 1, len(vertices), len(indices)))
        for vertex in vertices:
            output.write(struct.pack("<8f", *vertex))
        output.write(struct.pack(f"<{len(indices)}I", *indices))


def append_quad(vertices, indices, center, right, up):
    normal = tuple(
        right[(i + 1) % 3] * up[(i + 2) % 3] - right[(i + 2) % 3] * up[(i + 1) % 3]
        for i in range(3)
    )
    first = len(vertices)
    for horizontal, vertical, u, v in [(-1, -1, 0, 1), (1, -1, 1, 1), (1, 1, 1, 0), (-1, 1, 0, 0)]:
        position = tuple(
            c + (horizontal * r + vertical * t) * 0.5
            for c, r, t in zip(center, right, up)
        )
        vertices.append((*position, *normal, u, v))
    indices.extend(first + offset for offset in (0, 1, 2, 0, 2, 3))


def make_sphere():
    slices, stacks = 32, 16
    row_size = slices + 1
    vertices, indices = [], []
    for stack in range(stacks + 1):
        v = stack / stacks
        latitude = v * math.pi
        radius = 0 if stack in (0, stacks) else math.sin(latitude)
        height = math.cos(latitude)
        for section in range(row_size):
            u = section / slices
            # Duplicate the first position with U=1 to preserve the texture seam.
            longitude = 0 if section == slices else u * math.tau
            normal = (radius * math.cos(longitude), height, radius * math.sin(longitude))
            vertices.append((*(component * 0.5 for component in normal), *normal, u, v))

    for stack in range(stacks):
        for section in range(slices):
            top = stack * row_size + section
            bottom = top + row_size
            # Only one triangle per section is nondegenerate at each pole.
            if stack != 0:
                indices.extend((top, top + 1, bottom))
            if stack != stacks - 1:
                indices.extend((top + 1, bottom + 1, bottom))
    return vertices, indices


def main():
    directory = Path(__file__).resolve().parents[1] / "Assets" / "Meshes" / "Primitives"
    directory.mkdir(parents=True, exist_ok=True)

    x, y, z = (1, 0, 0), (0, 1, 0), (0, 0, 1)
    negative_x, negative_y, negative_z = (-1, 0, 0), (0, -1, 0), (0, 0, -1)
    vertices, indices = [], []
    for face, right, up in (
        (x, negative_z, y), (negative_x, z, y),
        (y, x, negative_z), (negative_y, x, z),
        (z, x, y), (negative_z, negative_x, y),
    ):
        append_quad(vertices, indices, tuple(component * 0.5 for component in face), right, up)
    write_mesh(directory, "Box", vertices, indices)

    vertices, indices = [], []
    append_quad(vertices, indices, (0, 0, 0), x, negative_z)
    write_mesh(directory, "Plane", vertices, indices)
    write_mesh(directory, "Sphere", *make_sphere())


if __name__ == "__main__":
    main()
