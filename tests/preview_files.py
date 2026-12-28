"""Exercise the host preview executable, optionally slicing the coupon with Cura 5.8."""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]


def check(executable, path, expected, success=False):
    result = subprocess.run([executable, path], capture_output=True, text=True, timeout=10)
    output = result.stdout + result.stderr
    if (result.returncode == 0) != success or expected not in output:
        raise AssertionError(f"Expected {expected!r} for {path.name}, got {output}")
    return output


def check_trace(executable, path, expected_slots, expected_pulses):
    """Reconcile every exported slot against independent job totals."""
    result = subprocess.run([executable, "--trace", path], capture_output=True,
                            text=True, check=True, timeout=30)
    rows = csv.DictReader(result.stdout.splitlines())
    previous = 0
    pulses = [0] * 4
    slots = 0
    for row in rows:
        time = float(row["time_s"])
        steps = [int(row[axis]) for axis in "xyze"]
        if time <= previous or max(map(abs, steps)) != 1:
            raise AssertionError(row)
        pulses = [count + abs(step) for count, step in zip(pulses, steps)]
        previous = time
        slots += 1
    if slots != expected_slots or pulses != expected_pulses:
        raise AssertionError((slots, pulses))
    if f"Estimated motion: {previous:.6f} s" not in result.stderr:
        raise AssertionError(result.stderr)
    return previous, result.stdout.splitlines()[-1]


def slice_coupon(cura, output):
    """Use a minimal start and end sequence supported by the preview parser."""
    resources = cura / "share/cura/resources"
    command = [
        cura / "CuraEngine.exe", "slice",
        "-j", resources / "definitions/creality_ender3pro.def.json",
        "-s", "roofing_layer_count=0",
        "-s", "layer_height=0.2",
        "-s", "layer_height_0=0.2",
        "-s", "adhesion_type=none",
        "-s", "machine_start_gcode=G28",
        "-s", "machine_end_gcode=M84",
        "-e0", "-l", "tests/first-print-square.stl", "-o", output,
    ]
    env = dict(os.environ, CURA_ENGINE_SEARCH_PATH=str(resources / "extruders"))
    result = subprocess.run(command, env=env, cwd=ROOT, capture_output=True, timeout=30)
    log = result.stdout + result.stderr
    if result.returncode or b"[error]" in log:
        raise RuntimeError(log[-2000:].decode(errors="replace"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cura", type=Path, help="UltiMaker Cura 5.8.0 installation directory")
    args = parser.parse_args()
    executable = args.executable.resolve()
    with TemporaryDirectory() as directory:
        path = Path(directory) / "simulation.gcode"
        path.write_bytes(b"G28\r\nG1 X1 F60")
        check(executable, path, "1 moves, 80 coordinated slots", success=True)
        path.write_text("G28\nG1 X1 F600\nG92 E0\nG1 X0 E-1\n")
        elapsed, last = check_trace(executable, path, 173, [160, 0, 0, 93])
        if not math.isclose(elapsed, 0.24) or last != "4,2,0.240000000,-1,0,0,-1":
            raise AssertionError(last)
        for data, expected in [
            (b"; empty\n", "no motion"),
            (b"G28\nG1 X0 F600", "no motion"),
            (b"G28\nG1 X1 F60\nG2 X1", "Line 3: unsupported"),
            (b"G28\nG1 X1 F60\nM104 S200", "active heater request"),
            (b"G28\nG1 X1 F60\nM140 S50", "active heater request"),
            (b"G28\nG1 X1 F60\x00", "Line 2: binary"),
            (b";" * 1024, "Line 1: binary"),
        ]:
            path.write_bytes(data)
            check(executable, path, expected)
        print("File handling checks passed.")
        if args.cura:
            slice_coupon(args.cura.resolve(), path)
            report = check(executable, path, "434 moves, 213125 coordinated slots", success=True)
            check_trace(executable, path, 213125, [176909, 178474, 240, 11128])
            if "Net filament 93.65223 mm" not in report or "240 pulses" not in report:
                raise AssertionError(report)
            print(report)


if __name__ == "__main__":
    main()
