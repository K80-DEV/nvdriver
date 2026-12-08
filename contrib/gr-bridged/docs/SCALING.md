# Scaling gr-bridged to a second card (M11): design note

**Status: design only.** Nothing here has run on two cards. No claim is made about a second card's behaviour. Labels:

- **[C]** code in this tree, cited by file;
- **[U]** upstream nvdriver code;
- **[E]** an offline check in this tree, saved as evidence;
- **[H]** a hypothesis to verify on the rig.

The ledger's dual-card note already states the intent: "a second full node set per card + per-card daemon instance behind separate sockets", with BAR1/BAR2 aperture sizes per card as the constraint to verify. This note turns that into concrete changes and checks.

## 1. What is already per card

- [U] Every GPU has its own RM device node, `/dev/nvidia-rs-rmapi-gpu<minor>`. RM clients, devices, subdevices, TSGs and channels are created per file and per GPU.
- [U] The CHID space is per GPU. The planner reads the CHID count from that card's BAR0 0x2008. The 128-channels-per-TSG limit is per TSG.
- [C] The tickets, payload slots, engine state machine (READY/DRAIN/FAULT) and LOST handling all live inside one daemon process. A second process shares none of them.

## 2. What is single-card today, and the change for each

| Area | Today | Per-card change |
|---|---|---|
| Card selection | [C] `spine/rmapi_probe74.c` takes the **first** `valid == 1` entry from the card-info ioctl (0xc8) and opens `/dev/nvidia-rs-rmapi-gpu<minor>` | `GR_CARD=<domain:bus:slot.fn>` selects the matching card-info entry. Refuse if it is absent. Refuse if `GR_CARD` is unset while more than one card is valid (no silent default once there are two). |
| Engine lock | [C] `GR_DEFAULT_LOCK` `/run/gr-bridged/engine.lock`: one owner per host | `/run/gr-bridged/<bdf>/engine.lock`: one owner **per card** (spec change, §6) |
| Control socket | [C] `GR_DEFAULT_SOCK` `/run/gr-bridged/control.sock` | `/run/gr-bridged/<bdf>/control.sock`. `grctl -s` already takes a path |
| Unit | [C] `systemd/gr-bridged.service` | template `gr-bridged@<bdf>.service` (draft in `docs/examples/gr-bridged@.service`) |
| Budget | [C] `grbudget`/`gr_budget_plan` per daemon | the same planner, with the other instances' sysmem passed as `--other-sysmem` (§3) |
| Metrics/STATUS | per daemon | STATUS gains `card=<bdf> bar0=<bytes> bar1=<bytes>` from the preflight (§4) |

**The card-selection change touches the certified spine.** It belongs in `spine/gr_park.patch` as one new hunk at the card loop:

```c
/* proposed, not applied */
const char *want = getenv("GR_CARD");
int nvalid = 0, pick = -1;
for (i = 0; i < 32; i++) if (cards[i].valid == 1) {
    nvalid++;
    if (want && card_matches(&cards[i], want)) pick = i;
    else if (!want && pick < 0) pick = i;
}
if ((want && pick < 0) || (!want && nvalid > 1)) { fprintf(stderr, "gr-spine: GR_CARD ...\n"); return 78; }
minor = cards[pick].minor;
```

`card_matches()` parses `%x:%x:%x.%x` and compares it with `domain`, `bus`, `slot` and `function` from the struct `card` that the spine already declares.

**Re-certification:** on the existing one-card rig, `GR_CARD=<its bdf>` and `GR_CARD` unset must both give the same PD1 verdict and the same warm-up results as the certified binary. Until then the hunk stays out.

## 3. Shared budgets: two instances share one module

- [U] `kernel-open/nvidia/rmapi_node.c` charges every allocation against **module-wide** caps, under one ledger lock (`nv_rs_rmapi_alloc_lock`):
  - `nv_rs_rmapi_memory_max_pages()` = live GPUs × 256 MiB (or totalram/2 when runtime engines are on and that is larger);
  - `nv_rs_rmapi_total_max_pages()` = ram − ram/8.

  The second card raises the sysmem cap to 512 MiB. Both instances draw on that single pool, together with every other client of the module.
- [E] Planner runs for this shape are in `evidence/m11/grbudget-two-instances.txt` (32 GiB RAM):
  - one instance on two GPUs: 896 KiB against 512 MiB;
  - with the other instance's 896 KiB counted (`--other-sysmem=917504`): ok;
  - W=4, K=4: ok;
  - other clients near the cap: refused before any open.

  Each instance's spine uses 0.17% of the two-GPU cap, so the budget does not constrain two instances. It does constrain them next to a large CUDA-style client on the same module.
- Planner wording: its refusal message says "per-GPU budget", but the cap is module-wide. Rename it to "module sysmem budget" when this lands (cosmetic, not done here).
- Rule: each instance passes the other instances' configured sysmem as `--other-sysmem`. The packaging computes this from the instance count; the spine's sysmem is fixed at 14 × 64 KiB.

## 4. Per-card BAR aperture checks (preflight)

These run in the daemon **before** any channel exists. They use the card-info entry the spine already fetches (`reg`, `reg_size`, `fb`, `fb_size`), plus sysfs for the same BDF. A failure exits 78 (configuration). The unit lists 78 next to 75 in `RestartPreventExitStatus`, so a wrong card config does not restart-loop.

1. **BAR0 present and sized:** `reg_size` is non-zero and covers every BAR0 offset the spine touches (0x2008 among them).
   - The minimum is **derived, not assumed**: log every map the spine makes (offset, length, which BAR) in one one-card run, and set the check from that log.
   - [H] TU104's BAR0 is 16 MiB.
2. **BAR1 per card:** the spine's vidmem mappings plus headroom fit in this card's `fb_size`.
   - Do not reuse card A's value for card B. Resize state is per card: on the host, the TU104 stayed at 256 MiB until a runtime resize took it to 8 GiB.
   - The preflight records `fb_size`, so STATUS shows which aperture an instance runs with.
3. **Card info agrees with sysfs:** `fb_size` equals the size of the BDF's BAR1 resource in `/sys/bus/pci/devices/<bdf>/resource`. A mismatch means the driver and the PCI core disagree. Refuse.
4. **Driver ownership:** `/sys/bus/pci/devices/<bdf>/driver` resolves to the `nvidia_rs` PCI driver, and no other instance lock for this BDF is held.
5. **Guest MMIO window** (VM deployment) [H]: two 8 GiB BAR1s need a 64-bit PCI hole larger than 16 GiB in the guest (q35/OVMF `pci-hole64-size` or equivalent). Check it when the VM is defined, not in the daemon. A too-small hole shows up as a BAR the guest could not assign. Check 3 then refuses.
6. **IOMMU isolation** (host side): each card sits in its own IOMMU group, and the whole group is passed through. That is standard VFIO, recorded here so the VM definition is reviewed for it.

A preflight that always passes on one card cannot prove itself. Its tests need fixtures: fake card-info arrays and a fake sysfs tree with matching and mismatching BAR1 sizes, alongside the budget checks in `tests/test_workers.c`. They land with the code, not with this note.

## 5. Failure isolation

| Isolated per instance | Shared, so one card can affect the other |
|---|---|
| socket, lock, tickets, payload slots | the `nvidia_rs` module, its global memory ledger, its locks |
| channels, TSG, CHIDs, engine FAULT/LOST | the VM (if both cards are passed into one guest) |
| systemd restart and watchdog | the kipbox launcher's D-state reboot rule (M6) |

The last row matters most.

- **On the fork today:** the park waits in `wait_event_timeout`, which shows as D, and the launcher reboots the guest on a D-state nvidia task (docs/M6-WEDGE.md). A restart of either instance would then take both cards down with the VM.
- **On upstream (#513, #614):** the wait is idle and does not show as D, and the module no longer pins itself.

**Rule:** run two instances only on a module that has #513 and #614, and use the corrected launcher rule from the review (`corrected-patches/kipbox-launcher-dstate.patch`). Otherwise card isolation is fiction.

## 6. Spec change needing sign-off

The hard constraint "one engine owner, enforced by a lockfile" becomes "one engine owner **per card**, enforced by a per-card lockfile". Two daemons then drive two engines. This is the intent of the dual-card note, but it changes a stated invariant, so it is listed for Katy's sign-off rather than assumed (HANDOFF open questions).

## 7. Test plan for when a second card exists (not run)

1. One-card regression: the current rig, template unit, `GR_CARD` set. Same results as the certified binary: `accept_batch`, `soak` with N > 150, `restart_cycle`.
2. Two instances, idle: both READY. STATUS shows different `card=`, `bar1=` and CHIDs. A `grbudget` run with the real numbers is ok.
3. Two instances under load: `soak.sh` against both sockets at once. Per-instance p50/p95 within 10% of the one-instance run. Zero LOST.
4. Isolation: restart instance A in the middle of B's soak. B sees no LOST, no FAULT and no latency excursion beyond the restart window. No D-state task appears (M6 rule).
5. Wrong config: `GR_CARD` set to an absent BDF exits 78. A forced BAR1 mismatch (fixture) exits 78. Neither restart-loops.

## 8. Open questions

1. Are both cards in one guest, or one guest per card? Per-guest isolation removes the shared-VM row in §5, but costs a second VM.
2. Should the planner take an `--instances=N` shortcut instead of `--other-sysmem`?
3. Is 78 acceptable as the configuration exit code (sysexits `EX_CONFIG`)?
