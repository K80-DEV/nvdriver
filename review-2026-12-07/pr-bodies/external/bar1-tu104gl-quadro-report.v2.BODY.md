# geforce-bar1-resize: docs: report Quadro RTX 4000 (TU104GL), 0x610 VAL=7 resize works (v2)

**Patch:** `corrected-patches/bar1-0001-tu104gl-quadro-report.v2.patch`, on `base-hardware.md`/`base-script.sh` blobs `9723d21`/`9d44a85` (the same base as v1).

**Before opening (FINDINGS B6, B8):**

1. Comment on issue #7 with `check-report.txt`, the `journalctl -b -u geforce-bar1-resize` excerpt and the `lspci -vv` Region 1 lines. This makes #7 a complete report by the repo's own rule.
2. Confirm whether the maintainers merge into `noon-at-cgn/geforce-bar1-resize` or `Cinderella-Man/geforce-bar1-resize`.
3. Katy's go.

**What v2 fixes compared with v1:**

- B1: the row is inside the table, directly after the last row.
- B2: the route is `0x610`, and the label is `0x610 7`.
- B3: the `none` explanation states only the observation.
- B4: the driver is 615.71.09 (open).
- B5: the column conventions are followed.
- B7: the Xid claim is scoped to the Quadro.

**Checks run:**

- Upstream test 64's logic (label table ⊂ hardware.md rows): 7/7 labels match.
- Table placement: the row is at line 22, its previous line is a table row, and it has 14 columns, matching the header (`evidence/bar1-v2/`).
- The full upstream suite was run earlier on the v1 patch (106 cases, 100 pass, 6 skip). It was not re-run on v2: the suite refuses root, and this sandbox's scratch path is not reachable by a normal user. v2 differs from v1 only in the two added lines.

---8<--- body to paste ---8<---

Field report from a Quadro, the first in the table. A TU104GL Quadro RTX 4000 (Dell subsystem `1028:12a0`, vBIOS 90.04.62.00.05) in a Dell PowerEdge R730 (Xeon E5-2699 v3) was resized from 256 MiB to 8192 MiB BAR1 by the `0x610` VAL=7 route, under 615.71.09 (open), in two ways:

- by the boot service, over a hand-seeded vram record (the card is normally vfio-bound for passthrough, so the record unit never sees it);
- by a live `boot --card` after unbinding it.

`lspci -vv` shows Region 1 `[size=8G]` after both paths. After rebinding, the journal has no Xid or `RmInitAdapter` line for this card (excerpt in #7).

The row and the `LABELS` entry record the route the card took (`0x610`, n=7), as the other rows do.

One observation to ask about: `check --report`, run after the resize under stock 595.104.02, plans route `none`. 0x610 then reads `0x00001001` (not armed), while BAR1 is already 8192 MiB. The docs say the resize is re-applied at every boot, so this may mean the arm was cleared (for example by a function reset on rebind) while the BAR1 size stayed. Is that expected for this card?

Issue: #7

Prepared by Mara (AI assistant) at K80-DEV's direction. The measurements are ours, from the host named in the issue.

---8<--- end of body ---8<---

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
