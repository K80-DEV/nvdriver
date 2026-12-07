# FINDINGS — NVDriver PR-prep bundle review (2026-12-07)

Reviewer: Claude, working in a cloud container with no access to any host. Nothing was pushed, posted or opened upstream.
Bundle: `pr-prep-20261207-review.tar.gz`. All 46 files in `MANIFEST.sha256` matched (`evidence/manifest-verify.txt`, rc=0).
`MANIFEST.sha256` does not list itself, which is expected.

## How the findings were checked

- **Base fidelity.** Each pinned base file was compared with the real upstream commit, fetched read-only over git:
  - llama.cpp `c0bdc415` → `ggml/src/ggml-cuda/ggml-cuda.cu` blob `c94ed7c` (matches `base-ggml-cuda.cu`);
  - geforce-bar1-resize `5033f430` → `docs/hardware.md` blob `9723d21` and `scripts/geforce-bar1-resize` blob `9d44a85` (both match);
  - geforce-dynbar1-p2p `13533a2e` → `README.md` blob `7bb0214` (matches).
- **Applying the patches.** Every patch applies cleanly (`git apply --check`), which agrees with `applycheck.txt`.
- **bar1 checks.** The bar1 patched script passes `bash -n`. The upstream stand-in suite (`tests/run.sh`) passes with the patch applied: 100 passed, 0 failed, 6 skipped. The 6 skips are the cases that clone dynbar1, which is offline here. Log: `evidence/bar1-upstream-tests-with-patch.log`.
- **dynbar1 evidence.** The gist cited by dynbar1 (`K80-DEV/f85be247…`) was fetched. `report.txt` has sha256 `0a75e39b…`, matching the issue (`evidence/gist-report-sha256.txt`).
- **Not run.** nvcc is not available here, so neither llama probe was compiled.

Severity scale: **blocker** = do not open the PR as is · **major** = wrong or overstated claim, or a schema break · **minor** = should fix · **nit**.

---

## 1. llama/ — `ggml-cuda: value-initialize nvmlDevice_t (CUDA 13 compile fix)`

### L1 — blocker — the root cause is unproven, and upstream CI contradicts it
- **Where:** `llama/BODY.md:7`, `llama/0001-nvmlDevice_t-value-init.patch:7-8`
- **Claim:** "CUDA 13's `nvml.h` changed `nvmlDevice_t` from a pointer typedef to an opaque value type".
- **Evidence against:**
  - The bundle contains no line from the `nvml.h` that was actually used, and no record of where the compiler found it.
  - At the pinned base `c0bdc415`, llama.cpp's own CI builds this exact line (`base-ggml-cuda.cu:368`, `= nullptr`) with CUDA **13.5** on several jobs:
    - `.github/workflows/build-cuda-windows.yml:43,46` (`cuda: '13.5'`);
    - `.github/workflows/ci-self-hosted-cuda.yml:53` (`nvidia/cuda:13.5.0-devel-ubuntu26.04`);
    - `.github/workflows/docker.yml:107-108` (cuda13 images);
    - the release jobs ship `ubuntu-cuda-13.5` binaries.
  - If stock CUDA 13 headers rejected `nullptr`, upstream master would not build.
  - `FUNCTIONALITY-CONTEXT/SWITCH-LOG.md:23-24` says nvcc 13.0.88 was "flat-installed" from four `.deb` files. NVML headers ship in a separate package (`cuda-nvml-dev-*`). It is therefore quite possible that `#include <nvml.h>` resolved to some other header, for example one from the staged 615 userspace or a distro package.
- **Most likely reading:** this is a local toolchain or header-provenance problem, not an upstream bug. From memory, NVML has always declared `typedef struct nvmlDevice_st* nvmlDevice_t;`. I could not open CUDA 13.0.88's header here to confirm that.
- **Fix before any PR:**
  1. Capture `nvcc --version`.
  2. Capture the resolved header path: `echo '#include <nvml.h>' | nvcc -E -x cu - | grep -m1 'nvml.h'`.
  3. Capture `grep -n 'nvmlDevice_t;' <that path>`.
  4. Compile `probe-nullptr.cu` inside a stock `nvidia/cuda:13.0.x-devel` image.
  - If the stock image compiles `nullptr`, drop the PR and fix the local include path instead.
  - If it fails there too, keep the PR and quote the stock header line in the body.

### L2 — major — the toolchain evidence does not show what the body says
- **Where:** `llama/BODY.md:18`, `llama/build-toolchain.txt:1-7`
- **Problem:**
  - The body says "`build/CMakeCache.txt` records the 13.0.88 compiler". The excerpt records only a path (`/usr/local/cuda-13.0/bin/nvcc`), not a version.
  - `CMAKE_CUDA_COMPILER_VERSION` is absent from the excerpt.
  - The probe logs (`nullptr-build.txt`, `braces-build.txt`) do not include the nvcc command line, so the include path is unknown.
- **Fix:** pin `nvcc --version` output and `CMAKE_CUDA_COMPILER_VERSION:STRING=…` from the cache. Record the exact probe command line.

### L3 — major — the body does not follow llama.cpp's PR template or AI rules
- **Where:** `llama/BODY.md:1-24`
- **What upstream requires** (llama.cpp `c0bdc415`):
  - `.github/pull_request_template.md` requires an *Overview*, *Additional information*, and *Requirements* section. The template says: "do NOT delete this section, otherwise your PR may be rejected". *Requirements* holds the contributing-guidelines line and an "AI usage disclosure: YES/NO" field.
  - `AGENTS.md` (rules for agents):
    - no headings, bold or long bullet lists inside sections;
    - ASCII only, so no `→` or `—` (BODY uses both);
    - a footer `_Written with <assistant>_`;
    - commit trailer `Assisted-by:`, never `Co-authored-by:`;
    - new contributors may have only one open PR.
- **Problems:**
  - The body uses its own What/Why/Verification/Scope headings.
  - The commit message (`patch:7-23`) is verbose. It ends with "Prepared by Mara (AI assistant)…" instead of an `Assisted-by:` trailer.
- **Fix:** a corrected template-shaped body is in `pr-bodies/external/llama-nvml-value-init.BODY.md`. It is held pending L1.

### L4 — minor — "runs inference (server benches)" is not pinned
- **Where:** `llama/BODY.md:18`
- **Problem:** `build-toolchain.txt` lists four `.so` names. No bench output is in the bundle.
- **Fix:** pin a short `llama-bench` or server log, or drop the clause.

### L5 — nit — the location description is imprecise
- **Where:** `llama/BODY.md:3`
- **Problem:** "One line in `ggml_cuda_init()`" is imprecise. The line is inside the `should_use_fp32_acc` lambda defined in `ggml_cuda_init` (`base-ggml-cuda.cu:368`).
- **Fix:** link the line with a permalink, as llama.cpp's AGENTS.md asks.

### Correctness of the code change itself
- `= {}` is valid for both a pointer typedef and a class type.
- The handle is written by `get_device()` before `get_brand()` reads it, so there is no behaviour change.
- The patch does exactly what it says, and nothing more. The problem is entirely the *justification* (L1).

---

## 2. bar1/ — `docs: report Quadro RTX 4000 (TU104GL), 0x610 VAL=7 resize works`

### B1 — blocker — the new row lands outside the table
- **Where:** `bar1/0001-tu104gl-quadro-report.patch:33-38`, `bar1/base-hardware.md:21-23`
- **Problem:**
  - The table ends at line 21, and line 22 is blank. The hunk inserts the row after the blank line.
  - After applying, `docs/hardware.md:22` is empty, `:23` is the Quadro row, and `:24` is "Every other card is untested…" (verified with `cat -A`).
  - In GitHub Markdown, a pipe line with no header or delimiter row is not a table. The row renders as a paragraph merged with the following sentence.
  - Upstream test `64-labels-hardware-md` (`tests/cases-boot.sh:633-640`) is a line-oriented grep, so it **passes anyway**. CI will not catch this.
- **Fix:** insert the row directly after line 21, before the blank line. The corrected patch is `corrected-patches/bar1-0001-tu104gl-quadro-report.v2.patch`.

### B2 — major — `route none` records the post-resize state, not the route the card took
- **Where:** `bar1/0001…patch:37,49`; `bar1/check-report.txt:6,19,24`; `bar1/issue7.json` body steps 2-3
- **How labels are matched:**
  - `label()` (`base-script.sh:512-519`) keys on (ids, `lr`, n).
  - `lr` becomes `0x610` only when 0x610 bit 11 is set (`:1197-1198`, and `:1080-1081` for the boot log).
  - On this card 0x610 reads `00001001`, which is not armed: (0x1001>>11)&1 = 0. So `lr` stays `none`, and the label `none 7` matches **only in this post-resize state**.
- **What the evidence says:**
  - Issue #7 and SWITCH-LOG both say the card was resized by `route 0x610 VAL=7`.
  - Every other row in the table records the route used (`0x610` or `resize`).
  - On a fresh boot, the service plans route `0x610`, so the boot log's label lookup is `0x610 7` and prints `(untested)`.
- **Fix:**
  - Record `0x610` in the docs row's route column.
  - Add the LABELS entry `"10de:1eb1/1028:12a0 0x610 7 615.71.09 reported"`. Keep the `none 7` line too if the post-resize `check` should keep printing `reported`.
  - Both lines satisfy test 64 as long as the docs row carries `0x610`. With two LABELS lines, a single docs row with route `0x610` fails test 64 for the `none` line. So use two docs rows, or only the `0x610` label. The corrected patch uses one row (`0x610`) and one label (`0x610 7`).
  - Mention in the body that `check` after the resize prints route `none`.

### B3 — minor — the explanation of `route none` is unverified and conflicts with upstream docs
- **Where:** `bar1/BODY.md:14`, `patch:16-18`
- **Problem:**
  - The body says the route reads `none` "because the resize persists across boots".
  - Upstream documents the resize as re-applied at every boot (`base-hardware.md:43`).
  - A verified armed card reads `0x610=00001c81` (`:37`). This card reads `00001001` with a ReBAR list of only 256 MiB, yet BAR1 is 8192 MiB. That is consistent with the arm having been cleared (for example by a function reset on rebind) while the BAR1 size stuck.
- **Fix:** state only the observation: "after the resize, 0x610 reads 0x00001001 and BAR1 8192 MiB, so `check` plans `none`". Ask the maintainer whether that state is expected.

### B4 — minor — the driver differs between the docs row and LABELS
- **Where:** `patch:37` (row driver `595.104.02`), `patch:49` (label driver `615.71.09`)
- **Problem:**
  - Issue #7 says the resize events ran under 615.71.09 (open). The `check` run was later, under stock 595.104.02.
  - Other rows record the driver the resize ran under, for example `615.71.09 (open)`.
- **Fix:** use `615.71.09 (open)` in the row, and say in the body that `check --report` ran under 595.104.02.

### B5 — minor — column conventions are not followed
- **Where:** `patch:37`
- **Problems:**
  - Existing rows backtick id/subsys and `0x610`.
  - The card column describes the host (board/CPU/topology). This row says only "Quadro RTX 4000", although the issue names a Dell R730 with a Xeon E5-2699 v3.
  - The kernel column uses `Linux 7.0`-style names.
- **Fix:** applied in the v2 patch: "Quadro RTX 4000 8GB (TU104GL, Dell), Dell PowerEdge R730 (Xeon E5-2699 v3), normally vfio-bound for passthrough".

### B6 — major — issue #7 is not a "complete report" by the repo's own rule
- **Where:** `bar1/issue7.json` (body); rule in `bar1/base-hardware.md:5-7`; repo template `.github/ISSUE_TEMPLATE/compatibility-report.md`
- **Problem:**
  - The template asks for the `check --report` output, `journalctl -b -u geforce-bar1-resize`, `lspci -vv` Region 1, and Xid/AER lines.
  - Issue #7 has two journal lines and a suggested row in a 3-column format that is not the table schema.
  - The `check --report` output the PR row claims to be "literal" is not in the issue.
- **Fix (needs Katy's go):** add a comment on #7 with `check-report.txt`, the journal excerpt and the `lspci` Region 1 lines, and only then open the PR.

### B7 — minor — "zero Xid" is too broad and not pinned
- **Where:** `bar1/BODY.md:7`
- **Problem:**
  - No journal or dmesg file is in the bundle.
  - The same host's integrity report from 12-05 (the dynbar1 gist, `report.txt:83-84`) contains an Xid 31, but on the **other** card (04:00.0).
- **Fix:** scope the claim to the Quadro and pin the journal.

### B8 — nit — the canonical upstream is ambiguous
- **Problem:** the dynbar1 README links `Cinderella-Man/geforce-bar1-resize` (`dynbar1/base-README.md:111,131`), while PR-META targets `noon-at-cgn/geforce-bar1-resize`.
- **Fix:** confirm which repo the maintainers merge into before forking (open question Q3).

Tooling risk: LABELS parsing is whitespace-split (`read -r -a`). The added line is well-formed, so `check` output is unaffected beyond the new label. **Correctness:** apart from B1 and B2, the patch does only what the body says.

---

## 3. dynbar1/ — `docs: compatibility report row — GA104 + TU104GL cross-arch pair (TNS)`

### D1 — blocker — the attached report's FAIL lines are left out
- **Where:** `dynbar1/BODY.md:7,15`, `dynbar1/0001…patch:12,19`, `dynbar1/issue2.json` ("Whole-session kernel log: 0 AER, 0 DMAR, 0 RmInitAdapter failures")
- **What the cited report actually shows** (gist `report.txt`, sha `0a75e39b…`):
  - `:83` `FAIL Xid lines: 1`
  - `:84` `NVRM: Xid (PCI:0000:04:00): 31, pid=113859, name=xarch-p2p-probe, … MMU Fault … FAULT_PDE ACCESS_TYPE_VIRT_WRITE`
  - `:93` `FAIL integrity: no pair was tested`
  - `:97` `2 FAIL line(s)`
- **What was claimed:** "The stack builds, loads and runs cleanly" and "every number is from the attached run". `SWITCH-LOG.md:40-41` shows the team knew ("only remaining FAILs = that skip + probe-induced benign Xid31").
- **Why it matters:** a maintainer who opens the gist will see the contradiction immediately.
- **Fix:** state both FAIL lines and what they are:
  - the Xid 31 came from our own forced cross-arch peer-write probe on the 3070;
  - "no pair tested" is the by-design skip.

### D2 — major — TNS has a second cause on this board, and the row ignores it
- **Where:** `dynbar1/BODY.md:7`, `patch:12-15,36`
- **What upstream documents** (`dynbar1/base-README.md:257-267`):
  - Two cards on Intel root ports of **different sockets** get `TNS` from the driver's own topology check.
  - The affected ports are listed explicitly, including Haswell-EP `2f01`-`2f0b`.
  - Peer traffic across sockets measured about 0.23 GB/s for writes, about 25x slower than staging through host memory.
- **This host:**
  - The R730 has an E5-2699 v3 (Haswell-EP). `bar1/check-report.txt:15` shows the Quadro's root port `0000:80:02.0 8086:2f04`.
  - The report shows `SYS` topology and the cards on NUMA nodes 0 and 1 (`report.txt:10-11`).
- **Conclusion:** `nvidia-smi topo -p2p` TNS is expected here even for a same-architecture pair. The row attributes TNS only to "CUDA refuses peer access between Ampere and Turing".
- **Fix:** name both causes, for example: "TNS: cards on different Haswell-EP sockets (root ports `2f04`) and different architectures (GA104 + TU104); the report cannot separate the two."
- **This also changes item M9** (see below).

### D3 — major — "every number is from the attached run" is false
- **Where:** `dynbar1/BODY.md:7,15`, `patch:15-17,36`
- **Problem:**
  - "Staged `cudaMemcpyPeerAsync` byte-exact 1 MiB–1 GiB at ~5.8–5.9 GB/s", "managed-memory migration exact" and "15/15 soak" appear nowhere in `report.txt` (grep).
  - Issue #2 itself files them under "Extra empirical notes" and "beyond the report window".
  - SWITCH-LOG records different staged figures from the probe: 5.6 GB/s and 5.5 GB/s at 64 MiB (`SWITCH-LOG.md:34,63`).
- **Fix:** attribute each figure to its own artifact (§95 sweep sha), or drop it from the row.

### D4 — major — the row does not fit the table's stated scope or column meaning
- **Where:** `patch:36`, `dynbar1/base-README.md:39-40`
- **What the table says:**
  - It lists reports "From the issues of the original repository (`noon-at-cgn/geforce-dynbar1-p2p`)". Issue #2 was filed on `Cinderella-Man/geforce-dynbar1-p2p`.
  - The Result column's speeds are defined as integrity-test copies (A→B / B→A / both). The row's speeds are staged copies through host memory, and no integrity case ran.
  - Every existing Report link points at noon-at-cgn issues. The new `[#2]` link text collides with the existing `[#2]`, which is the 3080 Ti report.
- **Fix:**
  - Ask the maintainers on issue #2 whether they want a row at all, given that `README.md:115` already documents that cross-architecture pairs are refused.
  - If they do, use link text `Cinderella-Man#2`, and drop or rename the speeds so they are not read as P2P figures.

### D5 — minor — the Cards cell does not follow the mixed-pair convention
- **Where:** `patch:36`
- **Problem:**
  - The convention for a mixed pair (`base-README.md:47,53`) is: Card `` `id` `` (`` `vBIOS` ``) + Card `` `id` `` (`` `vBIOS` ``).
  - Subsystems are omitted, although other rows include them when known (`10de:146b`, `1028:12a0`).

### D6 — minor — the repo's CONTRIBUTING rules may exclude docs-only PRs
- **Problem:** CONTRIBUTING.md is inherited from NVIDIA open-gpu-kernel-modules and says non-functional changes are not accepted. The maintainers appear to add rows themselves.
- **Fix:** prefer asking on the issue (open question Q4).

### D7 — nit — the em dash forces a MIME-encoded subject
- **Where:** title `—` (`PR-META.md:5`, `patch:4-5`)
- **Fix:** use ASCII `-`.

**Correctness of the change itself:** one README row, nothing else touched.

---

## 4. REPORT.md and bundle hygiene

### R1 — major — the REPORT verdicts are overstated
- **Where:** `REPORT.md:16-18`
- **Problem:** the P1/P2/P3 "VALID" verdicts do not survive L1, B1 or D1.
- **Fix:** downgrade them to "HOLD — see FINDINGS L1/B1/D1".

### R2 — major (hygiene) — operational secrets are described in the log
- **Where:** `FUNCTIONALITY-CONTEXT/SWITCH-LOG.md:71-74`
- **Problem:**
  - The log records where a GitHub PAT was recovered from (a phone vault export path and entry name) and where it is staged on the host, plus the helper path. This review does not repeat those paths.
  - No token value is present.
  - Item M8 asks for SWITCH-LOG to be updated, and a log like this must never land in a public branch.
- **What I did:** the M8 branch adds only a template and new entries, with no such paths.
- **Recommendations:**
  - rotate that PAT, since its custody chain is now in a shared bundle;
  - keep SWITCH-LOG out of any repository.

### R3 — minor (hygiene) — internal addresses appear in the bundle
- **Where:** `WORKLOG.md:2,46`, `LEDGER-EXCERPTS.md` §100, and the iDRAC IP
- **Problem:** internal IP addresses for the host and its BMC appear in the bundle.
- **What I did:** none of them appear in any file I produced.

### R4 — nit — the manifest proves integrity, not origin
- **Problem:** `MANIFEST.sha256` is unsigned.
- **Fix:** if bundles are ever relayed through third parties, sign the manifest (for example `ssh-keygen -Y sign`).

---

## 5. Job 2 — where the spec and the code disagree

Where they disagree, I followed tested code behaviour as instructed, and the code says which choice it made.

| # | Spec says | Tested code / evidence says | Followed |
|---|---|---|---|
| S1 | round61 §3: unix **datagram** at `/run/gr-bridge.sock` | v1 wrapper uses `SOCK_STREAM` at `/run/gr-bridged/control.sock` (`gr_daemon_main.sh:13`); v1.1 per ledger §89 and backlog uses `SOCK_SEQPACKET` at the same path | SEQPACKET, `/run/gr-bridged/control.sock`, 0660 |
| S2 | Bundle says "certified v1.1 daemon files" | The bundled `gr_daemon_main.sh` and `gr-bridged.service` are **v1 (wrapper)**. The v1.1 C serve loop (`rmapi_probe75.c`, sha `04ba365c…`, ledger §89) is **not in the bundle** | The GR_PARK spine was rebuilt from `rmapi_probe74.c` and the §89 description; the hardware backend is labelled UNTESTED |
| S3 | `gr-bridged.service` comment: "watchdog on the guest reboots" | `Type=forking` with an ExecStart that never returns (`gr_daemon_main.sh:36` `wait $LISTENER`). systemd will hit the start timeout and restart it in a loop. `WatchdogSec=0` disables the watchdog the comment relies on | New unit: `Type=notify`, `WatchdogSec`, hardening (M12/N2/N9) |
| S4 | Warm-up: round61 §2 says **8**; backlog says **3** | `rmapi_probe74.c` has no warm-up phase; earlier probe blocks served as one | Default 3 (backlog), adjustable (N5) |
| S5 | Watch = poll-all-K **+ grace + RAWMISS** | The probe74 arm-C block (`:1289-1297`) has **no grace and no RAWMISS**; probe70 had both (`:916-930`, 8 s grace) | Implemented in the probe70 style; grace is configurable |
| S6 | Batching **K≤4** | Silicon proof with private full-refresh windows covers **K=2 only** (probe74 arm C, `:1266`, 20/20). K=4 was only ever run with the broken shared-scratch or under-refreshed shapes (§83-§86) | `max_k` default **2** on the hardware backend; 4 allowed behind `--max-k 4`, flagged experimental. Simulator tests cover K∈{1,2,4} |
| S7 | Taxonomy: 0x56/0x5b **alert** | RC census §D gives 0x56 and 0x5b the disposition **RETRY**; 0x1f is context-dependent (STOP refusal = normal; ALLOC c46f = refused form) | Classifier returns both: the backlog alert level and the census disposition, keyed on (operation, code) |
| S8 | r13 ring spec: one 64 KiB QMD frame = 256 slots | The QMD page is allocated with size `0x1000` (`:747`), but slots up to 119 (30 KiB) are written (`:893`, `:1270`). This relies on 64 KiB-aligned padding that no object owns | The hardware backend keeps the tested 4 KiB alloc for frame 15. **New** frames are allocated as full 64 KiB, labelled as a deviation |
| S9 | round61 §3: REAP returns `out_words[64]` | Every dispatch writes the same `VA_OUT` page with the same constants (`write_cst(…,VA_OUT,pay_lo)`, `:779`), so per-ticket output cannot be told apart | REAP returns `{ticket, state, completion_slot, payload, latency}` (backlog M1); out-words omitted |
| S10 | r13-lifecycle T1: the park D-state is a designed sleep | Upstream changed this after the campaign's pin: `59190a5d` (#614) parks in `TASK_IDLE`, and `6435d651` (#513) removed the runtime kthread's module self-pin that blocked `rmmod`. **Neither is in K80-DEV/nvdriver master or in `d3c2897`** | M6 root cause, see below |
| S11 | Completion slot `VA_COMP9+8*(k&511)` | The probe clears the comp9 page once at init (`:881`). Past 512 jobs a slot is reused, so a late write from an old job could land in it and match by coincidence | The engine zeroes a slot before reusing it. A job that misses its deadline is declared LOST, and LOST puts the engine in FAULT, which stops all new submissions until restart. A slot is therefore never reused while a late write to it could still land. Payloads are the client's value (S13), so they are not guaranteed unique; uniqueness is not what prevents a false match. |
| S12 | Backlog M5: "W workers on one channel" | r13 ring spec §5: multi-worker rules are untested; pools were private per channel | W workers = logical submitters with private QMD, window and completion sub-arenas on one channel, ring serialized by one lock. Hardware: untested |
| S13 | round61 §3 / backlog M1: SUBMIT carries a `payload_ref` | The certified spine has no client-buffer path. Its only per-job datum is the 32-bit word the QMD's semaphore release writes into the completion slot (`pay_lo`, `write_qmd(…, pay)`) | `payload_ref` is a u32 **value**. It is echoed in the completion slot and returned by REAP. It does not reference a buffer. |
| S14 | Backlog M8: `restore` follows the "S14 restore checklist" | No S14 document is in the bundle | `restore` is reconstructed from the SWITCH-LOG entry that closed the 2026-12-05 window. Open question Q5 in HANDOFF. |

### M6 — root cause, derived from source (no hardware here)

**The mechanism** (cited from the upstream tree):

1. `rmmod` failed. At `d3c2897`, the runtime kthread `nvidia_rs_rtN` took `try_module_get(THIS_MODULE)` through `nv_rs_irq_open`. The module refcount could therefore never reach 0, and `rmmod nvidia_rs` failed with "in use" (#491/#528, fixed by `6435d651`, #513, 2026-12-04).
2. The kthread looked wedged. Because the module stayed loaded, the kthread stayed parked. Before `59190a5d` (#614, 2026-12-05) it parked in `TASK_UNINTERRUPTIBLE`, which `ps` shows as `D`.
3. The launcher misread it. `kipbox-tu104-rmapi-probe74.sh:73-86` treats **any** `D`-state `*nvidia*` process as wedged, and runs `systemctl reboot`.

**The fix path:**
- Rebuild the guest's `nvidia_rs.ko` from upstream `900e2cf1`, which has both fixes.
- The M6 branch replaces the detector: a `D`-state task counts as wedged only if it is not an `nvidia_rs_rt*` park, or it stays in `D` beyond a grace period with an unchanged `wchan`.
- It also adds the 10× restart harness.

**Status:** root cause CONFIRMED in source; attribution to the observed incidents is SPECULATIVE. The 10× restart evidence is **pending a hardware window**, and is labelled as such in `HANDOFF.md`.

### M9 — finding that changes the plan

**The finding:** because of D2, true peer-to-peer on this R730 crosses QPI between Haswell-EP sockets. The driver refuses that topology (TNS) on its own. Upstream measured such paths at about 0.23 GB/s for writes and 1.3 GB/s for reads, against about 5.8 GB/s for staged copies.

**Consequence:** even a working libcuda cross-architecture patch would most likely make GPU-to-GPU copies slower on this host.

**Recommendation:** the research note in branch `feat/libcuda-xarch-peer-research` says to move both cards under one socket before spending any window on M9. The libcuda patch PoC is **not built**: no libcuda binary is available here, and the change would touch NVIDIA's proprietary userspace.

---

## 6. Job 2 — one entry per backlog item

Branches, heads and evidence are in `HANDOFF.md`. "Offline" means it was run in this sandbox on the simulator or with stubs. Nothing was run on hardware.

| Item | Delivered | Spec rows | Status |
|---|---|---|---|
| M1 control plane | SEQPACKET SUBMIT/REAP/STATUS/DRAIN, u32 tickets, explicit LOST, survives unknown verbs | S1, S2, S9, S13 | offline PASS; GR_PARK spine on TU104 not run |
| M2 batching | K≤4, one bell after the last push, poll all K + grace + RAWMISS, K=1 fallback | S5, S6, S8 | offline PASS for K = 1, 2, 4; default K=2; K=4 silicon unproven |
| M3 poll grain | `--poll-ms`, default 50, target ≤25; no idle polling | — | offline PASS; hardware latency not measured |
| M4 soak | `soak.sh` N≥200, drift, fd and RSS checks, kernel-log classification | S11 | offline PASS (4000 and 5000 dispatches) |
| M5 workers | W=2/4 logical workers, budget planner | S12 | offline PASS |
| M6 wedge | root cause (park in D before #614 + launcher rule + module pin before #513); detector + restart harness; corrected launcher patch | S10 | root cause confirmed in source; attribution to the incidents and rig restart ×10 pending |
| M7 taxonomy | alert level + census disposition | S7 | offline PASS |
| M8 dualcard-switch | real `patched-open` / `restore`, health gate, SWITCH-LOG template | S14 | offline PASS (8 cases); maintenance-window rehearsal pending |
| M9 libcuda research | the topology finding (§5, M9 above), RM-caps tap, writes-only probe, guarded runner | — | offline PASS (16 cases); probe not compiled; PoC not built |
| M10 codegen regen | report regenerated from a real build, IBT enforced | — | PASS (offline build) |
| M11 scaling | design note + draft template unit | — | design only |
| M12 packaging | install/verify/uninstall, Type=notify unit, watchdog, metrics, hardening | S3, S4 | offline PASS (also under ASan/UBSan); unit not run on the rig |
