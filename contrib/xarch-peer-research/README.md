# Cross-architecture peer access (GA104 + TU104GL): research notes and test kit

Backlog item M9. This directory has four parts:

- these findings;
- a userspace logger (`rmctl_tap.so`) that records what RM answers when CUDA asks whether two GPUs can peer;
- a writes-only peer probe (`xarch_write_probe.cu`);
- a staged, guarded test runner (`p2p_guarded.sh`).

It is not a merge demand. The deliverable is a way to find out where the gate is, and a safe order in which to test once it is open.

**Status labels used below:**

- **[O]** observed on the host (cited from the 2026-12-05 switch log);
- **[R]** derived from this repository's 580.178.04 reverse engineering;
- **[D]** documented by another tree's maintainers (not measured here);
- **[H]** hypothesis;
- **[NR]** written but not run.

None of this has been run on hardware. The tools were tested offline only (`tests/run.sh`, 16 cases).

## 1. What is known

- [O] Under the patched 615.71.09 kernel module with 615.71.09 userspace, CUDA works on each card alone. Context creation, allocation, memset, kernel launch and sync all succeed on GA104 (cc 8.6) and TU104GL (cc 7.5).
- [O] `cudaDeviceCanAccessPeer` returns 0 in both directions. A forced `cudaDeviceEnablePeerAccess` fails with `cudaErrorPeerAccessUnsupported`, both ways.
- [O] VMM path: `cuMemMap` of a device-0 handle into device 1's context succeeds. `cuMemSetAccess` for the other device then fails with `CUDA_ERROR_INVALID_DEVICE` (101).
- [O] The dynbar1 module's "refused" counter stayed at 0. No request reached the DynBar1 P2P machinery in the kernel.
- [O] Staged `cudaMemcpyPeerAsync` (host-bounced) is byte-exact for 64 MiB at about 5.6 GB/s. Two cards are usable today without true P2P.
- [O] The integrity harness reports the pair as `TNS (pair unsupported)` and skips it.
- [O] Topology: GA104 is on NUMA node 0 (CPU 1). TU104GL is on NUMA node 1 (CPU 2). Both are x16 with full-size BAR1 (8 GiB). The two cards hang off different CPU sockets.

## 2. The cross-socket finding comes first

Every GA104 → TU104GL transaction would cross the inter-socket link (QPI).

- **[D] Documented by the dynbar1 tree** (its README, section on cross-socket pairs; review FINDINGS D2):
  - Two cards on Intel root ports of **different sockets** get `TNS` from the driver's own topology check. The listed ports include Haswell-EP `2f01`–`2f0b`.
  - Peer traffic across sockets was measured there at about 0.23 GB/s for writes and about 1.3 GB/s for reads, against about 5.8 GB/s for copies staged through host memory.
- **[O] This host:**
  - The R730 has a Xeon E5-2699 v3 (Haswell-EP).
  - The Quadro's root port is `0000:80:02.0 8086:2f04`, which is on that list.
  - The 12-05 integrity report shows `SYS` topology with the cards on NUMA nodes 0 and 1.

Therefore:

1. Patching libcuda's architecture check is not enough. RM refuses this pair on topology alone, as it would a same-architecture pair.
2. Forcing both checks open would most likely make GPU-to-GPU copies **slower** than today's staged path (0.23 vs 5.6–5.8 GB/s). It would also put the traffic on the configuration where the peer-read hazard (section 5) is most plausible.
3. **Recommendation:** move both cards under one socket before spending any maintenance window on M9. Afterwards, `nvidia-smi topo -m` should show `NODE`/`PHB`/`PIX` rather than `SYS`. That is a hardware change and the operator's call.

Only after that is the architecture gate the remaining question. Phases 1–2 of the runner record topology and the RM answer, so the move can be confirmed by data.

## 3. Where is the gate? Method

There are three hypotheses:

- **H1, libcuda gate:** libcuda refuses mixed architectures by itself, whatever RM answers.
- **H2, RM gate:** the kernel module answers the P2P-caps query with a non-OK status for this pair, because of architecture or topology. libcuda passes that answer on.
- **H3:** both gates are shut.

The measurement that tells them apart: log the RM controls that libcuda issues inside `cudaDeviceCanAccessPeer`, and look at the answer.

- [R] The controls are `NV0000_CTRL_CMD_SYSTEM_GET_P2P_CAPS_V2` (0x12b, 8348-byte params) and `NV0000_CTRL_CMD_SYSTEM_GET_P2P_CAPS_MATRIX` (0x13a, 1352 bytes). Both go through the `NV_ESC_RM_CONTROL` ioctl (nr 0x2a). The NVOS54 layout is: `cmd` at +8, `params` at +16, `paramsSize` at +24, `status` at +28 (`src/nvidia/src/rmapi/server.rs`, `client.rs`).
- [R] In the V2 struct, `p2pCaps` is at +0x84 (READ 0x1, WRITE 0x2, PCI 0x4, NVLINK 0x8, ATOMICS 0x10, LOOPBACK 0x20, BAR1 0x40) and the status bytes start at +0x90. For a PCIe BAR1 pair, stock 580 returns caps 0x47.
- **Caveat:** these offsets come from 580.178.04. The 615 headers may differ. The decoder warns when `paramsSize` differs from 580. Check `ctrl0000system.h` in the 615 tree before trusting a decode.

`rmctl_tap.so` is an `LD_PRELOAD` shim that logs these calls with a hex dump of the params after the call. It changes nothing. `decode_p2p_caps.py` turns the log into per-pair caps and statuses. [H] The tap assumes libcuda issues its RM ioctls through libc `ioctl()`. If the log is empty while `canAccessPeer` is called, that assumption is wrong. In that case, record the raw syscalls with `strace -f -e trace=ioctl -X raw` and decode by hand.

How to read the result:

| RM answer for the pair | `canAccessPeer` | Conclusion | Where a fix would live |
|---|---|---|---|
| caps include READ/WRITE, status OK | 0 | H1: libcuda gate | libcuda (section 4) |
| status `GPU_NOT_SUPPORTED` / `NOT_SUPPORTED` | 0 | H2, architecture | kernel module source (open RM caps path), in the dynbar1 tree |
| status `IOH_TOPOLOGY_NOT_SUPPORTED` / `CHIPSET_NOT_SUPPORTED` | 0 | H2, topology (section 2): **expected on this host today** | move the cards under one socket; forcing it is slower and the highest-risk option |
| no P2P-caps control issued at all | 0 | H1, decided before asking RM | libcuda |

The VMM observation (`cuMemSetAccess` → 101 while `cuMemMap` succeeds) fits both H1 and H2, because libcuda caches the RM caps table. It does not settle the question by itself.

## 4. If H1: locating and patching the libcuda check (PoC NOT BUILT)

The PoC was not built here. It needs `libcuda.so.615.71.09`, which is not in the review bundle, and a host to verify on.

1. **Static.**
   - In `libcuda.so.615.71.09`, find the RM-control wrapper (the function that builds NVOS54 and calls `ioctl` with nr 0x2a), and its call sites that load the immediates 0x12b / 0x13a.
   - Follow where the returned per-pair caps are stored.
   - The refusal is a branch between that table and the `canAccessPeer` result that compares a per-device architecture or compute-capability field. Collect candidate sites with objdump/Ghidra.
2. **Dynamic.** Under gdb, run the probe in `--caps-only` mode with breakpoints on `cuDeviceCanAccessPeer` and the candidate branches. Only the branch whose flip changes the result is the gate. Record the file offset and the original bytes.
3. **Patch form.** A script, not a patched binary:
   - verify the input sha256;
   - write a patched copy into a separate directory (for example `/opt/nvidia-615-userspace-xarch/lib`);
   - verify the output sha256;
   - never modify the system or staged 615 copy in place.

   Select it per process with `LD_LIBRARY_PATH`, so rollback means "don't set it".
4. **Licence.** libcuda is proprietary. Keep the patch local and distribute only the script, which works on the operator's own copy. Whether even that is acceptable is Katy's decision before anything is published.

The "tinygrad-derived patch family", as we understand it, patches the open kernel modules to enable BAR1 P2P on GeForce boards. The dynbar1 tree already belongs to that family. It does not by itself lift a libcuda architecture check, so it cannot be cited as evidence that H1 is easy to fix.

## 5. Hazard: peer reads, and the writes-only fallback

- [O, third-party] Peer **reads** froze a public RTX 3090 test box under a P2P-patched driver. Writes were fine. This was not reproduced here.
- [H] A peer write is a posted PCIe transaction and needs no completion. A peer read is non-posted and waits for one, and a lost completion can stall the requester. That explains why reads hang where writes do not. It is a mechanism hypothesis, not a measurement.
- **Writes-only fallback.**
  - `xarch_write_probe` enables A → B only. B never gets access to A.
  - It stores into B's memory from a kernel on A (SM writes). With `--ce` it also pushes with `cudaMemcpyPeerAsync` on a stream owned by A.
  - It verifies with a local read on B.
  - [H] That a stream on the source device makes the copy engine push rather than pull is an assumption about libcuda. `p2pBandwidthLatencyTest` labels its default mode "P2P Writes" on the same basis.
  - **Not compiled or run** ([NR]).
- **What writes-only means for applications.**
  - Only code that controls the direction can use it, such as a strata transfer path where the producer pushes into the consumer.
  - Stock llama.cpp and CUDA libraries pick their own direction. Without proof that they never issue peer loads, they should keep host staging even if the gate opens.
  - `simpleP2P` is **not** writes-only: its kernel reads the peer buffer. That is why it runs in the reads phase.

## 6. Test plan (`p2p_guarded.sh`)

The phases run in order. Each phase runs only if all earlier phases passed. After every phase the runner checks the kernel taint D bit and new `NVRM: Xid` / AER uncorrected or fatal / "fallen off the bus" / `RmInitAdapter failed` lines. It stops at the first problem and never retries.

| # | Phase | Traffic | Runs when |
|---|---|---|---|
| 0 | preflight: `--oob-ready`, load ≤ `LOAD_MAX`, engine not running, no GPU compute apps, no D taint | none | always |
| 1 | `nvidia-smi topo -m`, `topo -p2p r/w/n` | none | always |
| 2 | `xarch_write_probe --caps-only` under `rmctl_tap.so`, then decode | caps query only | always |
| 3 | SM remote stores A→B, CE push A→B, CE push B→A | peer writes | gate open |
| 4 | `p2pBandwidthLatencyTest` (default write mode) | peer writes | `--with-bandwidth` |
| 5 | `simpleP2P`, `p2pBandwidthLatencyTest --p2p_read` | **peer reads** | `--allow-reads=OOB-READY` |

**Rules on the host:**

- The host is otherwise idle.
- Strata is stopped (`dualcard-switch patched-open --with-strata-stop`).
- Out-of-band power control (iDRAC) is open in a browser **before** starting.
- One root shell is already open.
- `timeout` cannot kill a task stuck in D state in the driver. A hang in phases 3–5 is recovered by OOB power. That is why phase 0 demands `--oob-ready` and why reads need a second, explicit argument.

**Expected outcome today:** `RESULT: GATE_CLOSED` after phase 2, with a topology status for the pair. Phases 0–2 send no peer traffic, so they are safe to run now. Run them again after any riser move: that run answers section 3's architecture question.

**Results** go to `p2p-results/<UTC>/`: `run.log`, one file per step, `rmctl-tap.log`, `caps-decoded.txt` and `klog-new.txt` on a stop. Attach the directory to the switch log entry.

## 7. Test report

| Item | Result |
|---|---|
| `rmctl_tap.so` builds with `-Wall -Wextra -Werror`; logs only 0x12b/0x13a by default (or all RM controls); ignores other ioctl types; passes errno through | PASS, offline (`tests/run.sh` 1–2) |
| Decoder: V2 caps and status, matrix per-pair caps, size warning | PASS, offline (3–4) |
| Runner preflight refusals (no OOB, busy host, D taint, engine running, compute apps, bad reads flag) | PASS, offline with stubs (5–10) |
| Runner phase order, writes-only default, reads last, stop on Xid, mismatch or hang | PASS, offline with stubs (11–16) |
| `xarch_write_probe.cu` | [NR] not compiled (no CUDA toolchain here) |
| libcuda patch PoC | [NR] not built (binary not available) |
| Anything on the host | not run |

## 8. Open questions

1. What do RM's P2P-caps controls return for this pair under 615.71.09 (phase 2)? This decides H1 vs H2.
2. Is moving one card to a riser on the other card's socket possible on this R730 (slot widths, power, cooling)?
3. Is a locally applied libcuda patch acceptable at all (licence), even if never distributed?
