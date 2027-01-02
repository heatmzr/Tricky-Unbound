#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 heatmzr
"""Fork pass: the loop src/s3fill.c needs, cut from the player's own translated game.

The course loader (the function of 0x0F7C90) fills one patch's vertex data per
turn of a loop, 0x0F7D40 up to 0x0F8626. s3fill.c refills a single patch while
racing and includes that loop. It is the game's code, so it is never in the
repository: this writes it to GEN_DIR/s3fill_loop.inc. Runs after every pass
that changes the translated code.

    make_s3fill.py GEN_DIR [--dry-run]
Idempotent. Stops if the loop can't be found, or leaves itself.
"""
import glob, os, re, sys

FIRST, AFTER = "loc_000F7D40: ;", "loc_000F8626: ;"


def main():
    args = [a for a in sys.argv[1:] if a != "--dry-run"]
    for path in sorted(glob.glob(os.path.join(args[0], "recomp_0*.c"))):
        with open(path, encoding="utf-8") as f:
            m = re.search(r"^void sub_000F7C90\(void\)\n\{.*?^\}", f.read(), re.S | re.M)
        if m:
            break
    else:
        sys.exit("make_s3fill: no function 0x0F7C90")
    fn = m.group(0)
    if fn.count(FIRST) != 1 or fn.count(AFTER) != 1:
        sys.exit("make_s3fill: the loop changed shape")
    loop = fn[fn.index(FIRST):fn.index(AFTER)]
    out = set(re.findall(r"goto (loc_\w+);", loop)) - set(re.findall(r"^(loc_\w+): ;", loop, re.M))
    if out or re.search(r"\breturn\b", loop):
        sys.exit("make_s3fill: the loop leaves itself: %s" % sorted(out))
    if "--dry-run" not in sys.argv:
        with open(os.path.join(args[0], "s3fill_loop.inc"), "w", encoding="utf-8", newline="\n") as f:
            f.write("/* Made by port/tools/fork/make_s3fill.py from your own disc's code: not for sharing. */\n" + loop)
    print("s3fill loop: %d lines" % loop.count("\n"))


main()
