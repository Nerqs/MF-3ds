#!/usr/bin/env python3
"""Runs tools/port/gen_assets.py and prints its files as make variables.

usage: data_list.py ROOT GEN_DIR REGION CC

DATA_SRC: the generated files. DATA_FROM: the originals they replace.
"""
import subprocess
import sys
from pathlib import Path

root, gen, region, cc = sys.argv[1:5]
out = subprocess.run(
    [sys.executable, f"{root}/tools/port/gen_assets.py", "--root", root, "--out", gen, "--region", region, "--cc", cc],
    check=True, stdout=subprocess.PIPE, text=True).stdout.split("\n")
top = Path(gen).resolve()
files = [Path(line.strip()).resolve().relative_to(top).as_posix() for line in out if line.strip()]
print("DATA_SRC :=", " ".join(f"{gen}/{f}" for f in files))
print("DATA_FROM :=", " ".join(f"{root}/{f.removeprefix('data/')}" for f in files))
