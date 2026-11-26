"""Compare physical-domain Celeris CBF snapshots from two equal-grid runs."""
import argparse
import csv
import itertools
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


def csv_base(value):
    return str(value)[:-4] if str(value).lower().endswith(".csv") else str(value)


def read_index(base):
    with open(base + ".index.csv", newline="", encoding="utf-8-sig") as stream:
        entries = list(csv.DictReader(stream))
    result = {}
    for row in entries:
        step = int(row["timestep"])
        if step in result:
            raise ValueError(f"Duplicate step {step}: {base}")
        result[step] = row
    return result


def read_block(reader, entry):
    nx, ny = int(entry["nx"]), int(entry["ny"])
    count = int(entry["row_count"])
    if count != nx * ny:
        raise ValueError("Invalid snapshot row count")
    values = np.asarray(list(itertools.islice(reader, count)), dtype=np.float64)
    if values.shape != (count, 6) or not np.isfinite(values).all():
        raise ValueError("Invalid full-domain data")
    if not (np.array_equal(values[:, 0], np.tile(np.arange(nx), ny)) and
            np.array_equal(values[:, 1], np.repeat(np.arange(ny), nx))):
        raise ValueError("Invalid physical grid order")
    return values


def compare_csv(cpu, gpu):
    indices = [read_index(base) for base in (cpu, gpu)]
    common = sorted(set(indices[0]) & set(indices[1]))
    if not common:
        raise ValueError("No common saved timesteps")
    if set(indices[0]) != set(indices[1]):
        print("Warning: unmatched steps are skipped")
    with open(cpu + ".csv", newline="", encoding="utf-8-sig") as a, open(
            gpu + ".csv", newline="", encoding="utf-8-sig") as b:
        readers = [csv.reader(a), csv.reader(b)]
        headers = [next(reader) for reader in readers]
        if headers[0] != headers[1] or headers[0] not in (
                ["x", "y", "eta", "h", "hu", "hv"],
                ["x", "y", "eta", "h", "u", "v"]):
            raise ValueError("CSV columns differ or are invalid")
        positions = [0, 0]
        for step in common:
            rows = [index[step] for index in indices]
            if any(rows[0][key] != rows[1][key] for key in ("nx", "ny")):
                raise ValueError(f"Grid dimensions differ at step {step}")
            times = [float(row["time"]) for row in rows]
            if not np.isclose(*times, rtol=1e-7, atol=1e-7):
                raise ValueError(f"Simulation times differ at step {step}: {times}")
            blocks = []
            for k, (reader, row) in enumerate(zip(readers, rows)):
                offset = int(row["first_data_row"])
                if offset < positions[k]:
                    raise ValueError("Nonmonotonic snapshot offsets")
                for _ in itertools.islice(reader, offset - positions[k]):
                    pass
                blocks.append(read_block(reader, row))
                positions[k] = offset + int(row["row_count"])
            diff = blocks[1][:, 2:] - blocks[0][:, 2:]
            for k, field in enumerate(headers[0][2:]):
                delta = diff[:, k]
                loc = int(np.abs(delta).argmax())
                x, y = blocks[0][loc, :2].astype(int)
                print(f"step {step} time {times[0]:.9g} {field:3} "
                      f"max |GPU-CPU| {abs(delta[loc]):.9g} "
                      f"RMSE {np.sqrt(np.mean(delta**2)):.9g} (i,j) {(x,y)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpu_base")
    parser.add_argument("gpu_base")
    args = parser.parse_args()
    cpu, gpu = csv_base(args.cpu_base), csv_base(args.gpu_base)
    if Path(cpu + ".index.csv").exists() and Path(gpu + ".index.csv").exists():
        compare_csv(cpu, gpu)
    else:
        for step in (0, 1):
            for field in ("w", "hu", "hv", "hc"):
                suffix = f"_{step}_{field}.cbf"
                maximum, rms, cell = compare(Path(cpu + suffix), Path(gpu + suffix))
                print(f"step {step} {field:2}   max |GPU-CPU| {maximum:.9g}   RMSE {rms:.9g}   (i,j) {cell}")
