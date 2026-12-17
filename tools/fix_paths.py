#!/usr/bin/env python3
"""Replace the hard-coded WSL path in tools/*.sh with a self-relative cd.

Every script began with `cd /mnt/d/Basalt`, which works only on this machine.
CI runs on a plain Linux checkout, so those scripts all failed there - the
build step itself was fine, but tools/mkdisk.sh (invoked from the Makefile)
could not change directory and the whole CI job died.

The replacement resolves the repository root from the script's own location,
so the scripts work anywhere.
"""
import glob
import re

OLD = "cd /mnt/d/Basalt"
NEW = 'cd "$(dirname "$0")/.."'

changed = 0
for path in sorted(glob.glob("tools/*.sh")):
    text = open(path, encoding="utf-8").read()
    if OLD not in text:
        continue
    text = text.replace(OLD, NEW)
    open(path, "w", encoding="utf-8", newline="\n").write(text)
    changed += 1
    print(f"fixed {path}")

print(f"{changed} script(s) updated")
