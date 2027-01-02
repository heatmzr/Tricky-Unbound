#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 heatmzr
"""Fork pass: the game's memory request and its GPU address masks, for OT_BIG_ARENA.

xboxrecomp/src/kernel/xbox_big_arena.h has both macros. Without XBOX_BIG_ARENA
they give the title's own values (0x3519998 bytes, mask 0x03FFFFFF), so the
game is as always. Sites: the request in the function of 0x0B298C, and six
`v & 0x03FFFFFF` of the D3D library that make an address for the GPU. The same
mask elsewhere in the game is not an address and stays.

    fix_bigarena.py GEN_DIR [--dry-run]
Idempotent. Stops if the code at any site changed shape.
"""
import glob, os, re, sys

MASKS = {  # the function: (register, the site's name in the log)
    0x001697B0: ("ecx", 0x1697B0),
    0x0016AF70: ("eax", 0x16AF70),
    0x0016B04C: ("eax", 0x16B04C),
    0x0016B1E0: ("ecx", 0x16B1E0),
    0x0016B45E: ("edx", 0x16B45E),
    0x00170201: ("eax", 0x170201),
}
REQ_OLD, REQ_NEW = "PUSH32(esp, 0x3519998);", "PUSH32(esp, XBOX_ARENA_REQUEST(0x3519998)); /* fork_bigarena */"


def main():
    args = [a for a in sys.argv[1:] if a != "--dry-run"]
    dry, done, had = "--dry-run" in sys.argv, 0, 0
    left, req = dict(MASKS), 1
    for path in sorted(glob.glob(os.path.join(args[0], "recomp_0*.c"))):
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        out = text
        for fn, (reg, site) in MASKS.items():
            m = re.search(r"^void sub_%08X\(void\)\r?\n\{.*?^\}" % fn, out, re.S | re.M)
            if not m:
                continue
            old, new = "%s = %s & 0x3FFFFFF;" % (reg, reg), "%s = xbox_gpu_mask(%s, 0x%X);" % (reg, reg, site)
            body = m.group(0)
            if body.count(new) == 1 and old not in body:
                had += 1
            elif body.count(old) == 1 and new not in body:
                out = out[:m.start()] + body.replace(old, new) + out[m.end():]
                done += 1
            else:
                sys.exit("sub_%08X: the mask is not there once (%d)" % (fn, body.count(old)))
            left.pop(fn)
        if REQ_NEW in out:
            req, had = req - 1, had + 1
        elif REQ_OLD in out:
            if out.count(REQ_OLD) != 1:
                sys.exit("the memory request is there more than once")
            out, req, done = out.replace(REQ_OLD, REQ_NEW), req - 1, done + 1
        if out != text and not dry:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(out)
    if left or req:
        sys.exit("not found: %s%s" % (", ".join("sub_%08X" % f for f in left), " the memory request" if req else ""))
    print("bigger memory: %d site(s) changed, %d already done" % (done, had))


main()
