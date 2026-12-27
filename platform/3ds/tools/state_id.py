#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""state_id.py <objcopy> <linker script> <list of objects> <build folder>

Prints the C file with the id of the save states: a hash of the objects whose
code and data they point to, without the debug information, and of the linker
script that places them.
"""
import concurrent.futures
import hashlib
import os
import subprocess
import sys
import tempfile


def main():
    objcopy, script, listing, build = sys.argv[1:]
    objects = open(listing).read().split()

    def digest(path):
        with tempfile.NamedTemporaryFile(dir=build) as out:
            subprocess.run([objcopy, "--strip-debug", "--remove-section=.comment", path, out.name], check=True)
            with open(out.name, "rb") as f:
                return hashlib.sha1(f.read()).digest()

    total = hashlib.sha1(open(script, "rb").read())
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for path, value in zip(objects, pool.map(digest, objects)):
            total.update(os.path.relpath(path, build).encode() + b"\0" + value)
    print("const unsigned long long gPortStateId = 0x%sULL;" % total.hexdigest()[:16])


main()
