#!/usr/bin/env python3
"""Decode rmctl_tap logs of the P2P-caps RM controls into a per-pair table.

Offsets are the 580.178.04 layouts recorded in this repository (src/nvidia/src/rmapi/client.rs).
They are NOT yet confirmed for 615.71.09: before trusting a decode, check the 615 open headers
(ctrl0000system.h) for the same struct, and compare the logged paramsSize (580: V2 = 8348, MATRIX = 1352).
"""
import re
import sys

# p2pCaps bits (NV0000_CTRL_SYSTEM_GET_P2P_CAPS_*), as used in client.rs.
CAP_BITS = {0x1: "READ", 0x2: "WRITE", 0x4: "PCI", 0x8: "NVLINK", 0x10: "ATOMICS",
            0x20: "LOOPBACK", 0x40: "BAR1"}
# NV0000_P2P_CAPS_STATUS_* names (open ctrl0000system.h; confirm against the 615 tree).
STATUS = {0: "OK", 1: "CHIPSET_NOT_SUPPORTED", 2: "GPU_NOT_SUPPORTED",
          3: "IOH_TOPOLOGY_NOT_SUPPORTED", 4: "DISABLED_BY_REGKEY", 5: "NOT_SUPPORTED"}
# p2pCapsStatus index order (NV0000_CTRL_P2P_CAPS_INDEX_*), first entries only.
STATUS_INDEX = ["READ", "WRITE", "NVLINK", "ATOMICS", "PROP", "LOOPBACK", "PCI", "C2C", "PCI_BAR1"]
V2_SIZE, MATRIX_SIZE = 8348, 1352


def caps_str(v):
    names = [n for b, n in CAP_BITS.items() if v & b]
    return f"0x{v:02x}" + (f" ({'|'.join(names)})" if names else " (none)")


def parse(lines):
    rec = None
    for line in lines:
        m = re.match(r"RMCTL .*cmd=0x([0-9a-f]+) .*size=(\d+) ret=(-?\d+) .*status=0x([0-9a-f]+)", line)
        if m:
            if rec:
                yield rec
            rec = {"cmd": int(m[1], 16), "size": int(m[2]), "ret": int(m[3]),
                   "status": int(m[4], 16), "bytes": {}}
            continue
        m = re.match(r"\s+([0-9a-f]{4}):((?: [0-9a-f]{2})+)", line)
        if m and rec is not None:
            base = int(m[1], 16)
            for i, b in enumerate(m[2].split()):
                rec["bytes"][base + i] = int(b, 16)
    if rec:
        yield rec


def u32(rec, off):
    return sum(rec["bytes"].get(off + i, 0) << (8 * i) for i in range(4))


def decode(rec, out):
    out.append(f"cmd=0x{rec['cmd']:x} size={rec['size']} ret={rec['ret']} rmStatus=0x{rec['status']:x}")
    if rec["cmd"] == 0x12b:
        if rec["size"] != V2_SIZE:
            out.append(f"  WARNING: size {rec['size']} != 580 layout {V2_SIZE}; offsets below may be wrong")
        out.append(f"  p2pCaps (+0x84): {caps_str(u32(rec, 0x84))}")
        for i, name in enumerate(STATUS_INDEX):
            s = rec["bytes"].get(0x90 + i, 0)
            out.append(f"  status[{name}] (+0x{0x90 + i:x}) = {s} {STATUS.get(s, '?')}")
    elif rec["cmd"] == 0x13a:
        if rec["size"] != MATRIX_SIZE:
            out.append(f"  WARNING: size {rec['size']} != 580 layout {MATRIX_SIZE}; offsets below may be wrong")
        na, nb = u32(rec, 0), u32(rec, 4)
        nb = nb or na
        ga = [u32(rec, 8 + 4 * i) for i in range(min(na, 8))]
        gb = [u32(rec, 40 + 4 * i) for i in range(min(nb, 8))] if u32(rec, 4) else ga
        for a in range(len(ga)):
            for b in range(len(gb)):
                cap = u32(rec, 72 + 4 * (a * 8 + b))
                out.append(f"  gpu 0x{ga[a]:x} -> 0x{gb[b]:x}: caps {caps_str(cap)}")
        # p2pCapsStatus starts at +840, but its element size is not recorded in this repo
        # (client.rs only zeroes it). Dump it raw instead of guessing the layout.
        raw = " ".join(f"{rec['bytes'].get(840 + i, 0):02x}" for i in range(64))
        out.append(f"  p2pCapsStatus raw (+840, 64 B, layout unconfirmed): {raw}")
    return out


def main(argv):
    src = open(argv[1]) if len(argv) > 1 else sys.stdin
    out = []
    for rec in parse(src):
        decode(rec, out)
    print("\n".join(out) if out else "no P2P-caps controls in log")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
