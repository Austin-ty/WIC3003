"""Build the real sensor driver against a host HAL and test each cold boot."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CASES = (
    "sampling, moving average, scaling and loss of a valid reading",
    "calibration error",
    "start error",
    "missing ADC completion",
    "completion at the 10 ms deadline",
    "ADC error interrupt",
    "32-bit tick wrap",
)


def build(folder):
    sources = [ROOT / "Src/sensor.c", HERE / "test_sensor.c"]
    if os.name == "nt":
        lib = folder / "sensor_test.dll"
        # The test uses no C runtime or Windows SDK functions.
        subprocess.run(["cl", "/nologo", "/std:c11", "/W4", "/WX", "/Zl", "/GS-", "/c",
                        f"/I{HERE}", f"/I{ROOT / 'Inc'}", *sources], cwd=folder, check=True)
        subprocess.run(["link", "/nologo", "/dll", "/noentry", "/nodefaultlib",
                        f"/out:{lib}", "sensor.obj", "test_sensor.obj"], cwd=folder, check=True)
    else:
        lib = folder / "sensor_test.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-shared", "-fPIC", f"-I{HERE}", f"-I{ROOT / 'Inc'}",
                        *sources, "-o", lib], cwd=folder, check=True)
    return lib


def main():
    if len(sys.argv) == 3:
        case = int(sys.argv[2])
        line = ctypes.CDLL(sys.argv[1]).run_case(case)
        if line:
            sys.exit(f"FAIL {CASES[case]} at test_sensor.c:{line}")
        print(f"PASS {CASES[case]}")
        return

    with tempfile.TemporaryDirectory() as folder:
        lib = build(Path(folder))
        for case in range(len(CASES)):
            subprocess.run([sys.executable, __file__, lib, str(case)], check=True)
    print(f"{len(CASES)} sensor scenarios passed.")


if __name__ == "__main__":
    main()
