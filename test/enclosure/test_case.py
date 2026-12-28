#!/usr/bin/env python3
"""Checks the printable case in enclosure/bridge.scad. Needs OpenSCAD.

  test_case.py <case>...

A case is the name of a board, or <board>-antenna for one with an external
antenna. For each: the case doesn't overlap the board or itself, both parts are
solid, and the STL files in the repo match the source.
"""

from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ENCLOSURE = Path(__file__).resolve().parents[2] / "enclosure"
OPENSCAD = os.environ.get("OPENSCAD", "openscad")
# Faces that touch leave a film of rounding errors
TOUCHING_MM3 = 0.3

# Settings that no STL file covers
CUSTOM = {
    "custom": {},
    "custom, two ports and an antenna": {
        "custom_length": 57,
        "custom_width": 28,
        "custom_usb_spacing": 13.4,
        "custom_antenna_out": 6.2,
    },
    "custom, small without headers": {
        "custom_length": 23.5,
        "custom_width": 18,
        "custom_thickness": 1,
        "custom_antenna_width": 9,
        "headers": "no",
    },
    "custom, external antenna": {"antenna": "yes"},
    "custom, external antenna, small without headers": {
        "custom_length": 23.5,
        "custom_width": 18,
        "custom_thickness": 1,
        "custom_antenna_width": 9,
        "headers": "no",
        "antenna": "yes",
    },
    "custom, external antenna, small with headers": {
        "custom_length": 23.5,
        "custom_width": 18,
        "custom_thickness": 1,
        "custom_antenna_width": 9,
        "antenna": "yes",
    },
}

Triangle = tuple[tuple[float, float, float], ...]


def read_stl(path: Path) -> list[Triangle]:
    # A header of 84 bytes. Then each triangle has its normal, three points and a number.
    return [(t[3:6], t[6:9], t[9:12]) for t in struct.iter_unpack("<12fH", path.read_bytes()[84:])]


def export(**settings: str | float) -> list[Triangle]:
    """Runs OpenSCAD. An empty result is an empty list."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "part.stl"
        defines = [
            arg
            for name, value in settings.items()
            for arg in ("-D", f'{name}="{value}"' if isinstance(value, str) else f"{name}={value}")
        ]
        run = subprocess.run(
            [
                OPENSCAD,
                "-q",
                "--export-format",
                "binstl",
                *defines,
                "-o",
                path,
                ENCLOSURE / "bridge.scad",
            ],
            capture_output=True,
            text=True,
        )
        if "top level object is empty" in run.stderr:
            return []
        if run.returncode or "WARNING" in run.stderr:
            raise RuntimeError(run.stderr)
        return read_stl(path)


def volume(triangles: list[Triangle]) -> float:
    return (
        sum(
            a[0] * (b[1] * c[2] - b[2] * c[1])
            + a[1] * (b[2] * c[0] - b[0] * c[2])
            + a[2] * (b[0] * c[1] - b[1] * c[0])
            for a, b, c in triangles
        )
        / 6
    )


def size(triangles: list[Triangle]) -> list[float]:
    return [
        max(p[i] for t in triangles for p in t) - min(p[i] for t in triangles for p in t)
        for i in range(3)
    ]


def is_solid(triangles: list[Triangle]) -> bool:
    """Each edge belongs to two triangles, which go along it in opposite directions."""
    edges = Counter((t[i], t[(i + 1) % 3]) for t in triangles for i in range(3))
    return bool(edges) and all(edges[b, a] == count for (a, b), count in edges.items())


def check(name: str, settings: dict[str, str | float], has_stl: bool) -> list[str]:
    problems = []
    overlap = abs(volume(export(part="clash", **settings)))
    if overlap > TOUCHING_MM3:
        problems.append(f"{name}: parts overlap by {overlap:.2f} mm3")
    for part in ("base", "lid"):
        triangles = export(part=part, **settings)
        if not is_solid(triangles):
            problems.append(f"{name}: the {part} is not solid")
        if has_stl:
            saved = read_stl(ENCLOSURE / "stl" / f"{name}-{part}.stl")
            if abs(volume(saved) - volume(triangles)) > 1 or any(
                abs(a - b) > 0.02 for a, b in zip(size(saved), size(triangles))
            ):
                problems.append(
                    f"{name}-{part}.stl is older than bridge.scad. Run: make -j4 enclosure"
                )
    return problems


def main() -> None:
    cases = []
    for name in sys.argv[1:]:
        board, _, antenna = name.partition("-")
        cases.append((name, {"board": board, "antenna": "yes" if antenna else "no"}, True))
    cases += [(name, {"board": "custom", **settings}, False) for name, settings in CUSTOM.items()]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        problems = [
            problem for result in pool.map(lambda case: check(*case), cases) for problem in result
        ]
    if problems:
        sys.exit("\n".join(problems))
    print(f"{len(cases)} cases fit")


if __name__ == "__main__":
    main()
