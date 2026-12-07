# HOLD: geforce-dynbar1-p2p - compatibility row GA104 + TU104GL (TNS)

**Status: HOLD. Do not open a PR.** Instead, post one comment on issue #2 (Cinderella-Man/geforce-dynbar1-p2p) after Katy's go, and let the maintainers decide whether they want a row.

**Why the PR is held** (FINDINGS D1–D7):

- **D1 (blocker):** the body says the run was clean. The attached report has two FAIL lines:
  - an Xid 31 from our own forced cross-arch peer-write probe on the 3070;
  - "no pair was tested", which is the by-design skip.
- **D2:** TNS has a second cause on this board. The cards sit on different Haswell-EP sockets (root port `8086:2f04`). The README documents TNS for that topology even for same-architecture pairs. The row blames only the architecture mismatch.
- **D3:** the staged-copy, managed-memory and soak figures are not in the attached report.
- **D4:** the table lists reports from noon-at-cgn issues only, and its speed columns are integrity-test P2P figures. `[#2]` also collides with an existing link.
- **D6:** the repo's CONTRIBUTING (inherited from open-gpu-kernel-modules) does not accept non-functional changes. The maintainers appear to add rows themselves.
- **D7:** ASCII title if it is ever sent.

---8<--- comment to post on issue #2 (draft) ---8<---

Follow-up to this report, correcting two things in it:

1. The attached integrity report is not fully clean. It has two FAIL lines:
   - `Xid 31` (MMU fault, `FAULT_PDE ACCESS_TYPE_VIRT_WRITE`) on 0000:04:00.0. It was caused by our own probe forcing a cross-architecture peer write after `cudaDeviceEnablePeerAccess` was refused. Nothing else produced an Xid.
   - "no pair was tested", the expected skip for this pair.
2. TNS here has two possible causes, and the report cannot separate them:
   - the architecture mismatch (GA104 + TU104GL);
   - the topology: the cards are on different sockets of a Haswell-EP R730 (root port `8086:2f04`), which the README already lists as TNS for any pair.

The staged-copy figures (cudaMemcpyPeerAsync through host memory, about 5.6 GB/s at 64 MiB) come from a separate probe run, not from the attached report. They are not P2P figures.

If a row for this pair is useful to you, we are happy to send one in whatever form you prefer. If not, this issue can serve as the record.

---8<--- end ---8<---

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
