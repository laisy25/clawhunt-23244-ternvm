#!/usr/bin/env python3
"""Print median wall-clock times for the public benchmark programs."""
import pathlib
import statistics
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parent.parent
exe = root / "build" / "tern"
for program in sorted((root / "bench").glob("*.tern")):
    times = []
    output = b""
    for _ in range(3):
        start = time.perf_counter()
        result = subprocess.run([str(exe), str(program)], capture_output=True)
        times.append(time.perf_counter() - start)
        output = result.stdout
        if result.returncode != 0:
            print(f"{program.name}: FAILED exit={result.returncode}")
            break
    else:
        print(f"{program.name:20s} {statistics.median(times) * 1000:8.2f} ms  output={output.decode().strip()}")
