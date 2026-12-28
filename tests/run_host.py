"""Build and run all board-independent checks with GCC and optional Cura."""

import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True, timeout=90)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cura", type=Path, help="Cura 5.8.0 installation directory")
    args = parser.parse_args()
    # Compile the same portable C modules as the firmware. The final binary
    # is the command-line preview, exercised through real input files.
    with TemporaryDirectory() as directory:
        for name, sources in [
            ("step_line_test", []),
            ("step_ramp_test", ["step_ramp"]),
            ("homing_test", ["homing", "step_ramp"]),
            ("preview_test", ["preview"]),
            ("preview", ["preview"]),
        ]:
            exe = Path(directory) / (name + ".exe")
            entry = "tools/preview.c" if name == "preview" else f"tests/{name}.c"
            run("gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                "-Ifirmware/src", entry, "firmware/src/step_line.c",
                *(f"firmware/src/{src}.c" for src in sources), "-lm", "-o", exe)
            if name == "preview":
                extra = ["--cura", args.cura.resolve()] if args.cura else []
                run(sys.executable, "tests/preview_files.py", exe, *extra)
            else:
                run(exe)


if __name__ == "__main__":
    main()
