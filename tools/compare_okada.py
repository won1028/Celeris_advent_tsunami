"""Compare physical-domain Celeris CBF snapshots from two equal-grid runs."""
import argparse
from pathlib import Path

import numpy as np


def open_grid(stream):
    counts = []
    for key in ("[nlon]", "[nlat]"):
        name, value = stream.readline().split()
        if name != key or int(value) <= 0:
            raise ValueError(f"Invalid {key} in {stream.name}")
        counts.append(int(value))
    if set(stream.readline().strip()) != {"="}:
        raise ValueError(f"Invalid CBF separator in {stream.name}")
    return counts


def compare(cpu, gpu):
    with cpu.open() as a, gpu.open() as b:
        nx, ny = open_grid(a)
        if open_grid(b) != [nx, ny]:
            raise ValueError("CPU and GPU grid dimensions differ")
        largest, squares, location = -1.0, 0.0, (0, 0)
        for j in range(ny):
            rows = [np.array(f.readline().split(), dtype=np.float64) for f in (a, b)]
            if any(row.size != nx or not np.isfinite(row).all() for row in rows):
                raise ValueError(f"Invalid or nonfinite CBF values at j={j}")
            diff = rows[1] - rows[0]
            squares += np.dot(diff, diff)
            i = int(np.abs(diff).argmax())
            if abs(diff[i]) > largest:
                largest, location = abs(diff[i]), (i, j)
        if a.read().strip() or b.read().strip():
            raise ValueError("Unexpected data after physical grid")
    return largest, (squares / (nx * ny)) ** 0.5, location


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpu_base")
    parser.add_argument("gpu_base")
    args = parser.parse_args()
    for step in (0, 1):
        for field in ("w", "hu", "hv", "hc"):
            suffix = f"_{step}_{field}.cbf"
            maximum, rms, cell = compare(Path(args.cpu_base + suffix), Path(args.gpu_base + suffix))
            print(f"step {step} {field:2}   max |GPU-CPU| {maximum:.9g}   RMSE {rms:.9g}   (i,j) {cell}")
