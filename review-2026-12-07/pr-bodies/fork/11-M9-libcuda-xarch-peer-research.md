# contrib/xarch-peer-research: cross-arch peer access findings and test kit [M9]

Branch `feat/libcuda-xarch-peer-research` @ `6123a1bf`, on upstream `900e2cf1`. Independent.

**This is research, not a merge demand.** It can land as documentation and tools, or stay as a branch.

## Summary

- **Main finding.** GA104 (NUMA 0) and TU104GL (NUMA 1) are on different Haswell-EP sockets; the Quadro's root port is `8086:2f04`. The dynbar1 tree documents `TNS` from the driver's own topology check for such pairs, and about 0.23 GB/s for peer writes across sockets, against about 5.6–5.8 GB/s for staged copies. A libcuda architecture patch alone would therefore not open the pair. Forcing it open would most likely be slower than today's staged path.
- **Recommendation:** move both cards under one socket before spending any window on M9.
- **Gate identification.** `rmctl_tap.so` is an `LD_PRELOAD` shim that logs the `NV0000_CTRL_CMD_SYSTEM_GET_P2P_CAPS_V2/MATRIX` RM controls (0x12b/0x13a; NVOS54 layout from this repo's 580 work) and RM's answer. `decode_p2p_caps.py` decodes them. Together they tell a libcuda gate apart from an RM caps gate (architecture or topology).
- **Hazard handling.**
  - `xarch_write_probe.cu`: a peer **writes-only** probe (SM remote stores, CE push). It is not compiled.
  - `p2p_guarded.sh`: a staged runner. The order is preflight, topology, caps, writes. Write-mode bandwidth and peer **reads** (`simpleP2P`, `--p2p_read`) run only on explicit flags, reads last. It checks health after every phase, stops at the first problem and never retries.
- **libcuda patch PoC: NOT BUILT.** The 615 binary is not available here. Licensing also needs a decision first.

## Provenance & Clean-Room Parity

- Evidence category: `[x] Static REA / disassembly` (RM control IDs and offsets from this repo's 580 work, labelled unconfirmed for 615) | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`

## Validation Checklist

- [x] `bash contrib/xarch-peer-research/tests/run.sh`: PASS, 16 cases:
  - the tap builds with `-Werror`, logs only the P2P-caps controls, ignores other ioctl types and passes errno through;
  - decoder output, including the size-mismatch warning;
  - six preflight refusals;
  - phase order and writes-only by default;
  - stops on Xid, data mismatch and hang.
- [ ] Rust / kernel-module / codegen / QEMU gates: n/a
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only (no NVIDIA binary or patched binary in the tree)

## Acceptance evidence

`evidence/m9/tests.log`.

## Not tested

Anything on the host. Phases 0–2 send no peer traffic and are safe to run now. They should report GATE_CLOSED with a topology status.

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
