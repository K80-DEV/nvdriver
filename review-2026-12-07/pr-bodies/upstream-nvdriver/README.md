# Sample PRs for upstream nvdriver/nvdriver

These are **drafts**: nothing has been pushed or opened. Each one follows the upstream `.github/PULL_REQUEST_TEMPLATE.md` headings. Send order, after Katy's go:

1. **U1:** codegen validation report regeneration. Smallest and self-contained, and it fixes a stale committed report.
2. **U3:** runtime kthread park-state docs. Docs only, and useful to anyone who writes a watchdog.
3. **U2:** gr-bridged contrib. Open an issue first and ask whether upstream wants a userspace contrib at all. If yes, send it as the stacked series, M7+M1 first. Upstream CONTRIBUTING asks for focused, atomic PRs.

| Draft | Branch (local) | Base | Head |
|---|---|---|---|
| U1 | `feat/codegen-validation-regen` | upstream `900e2cf1` | `b6914fc3` |
| U2 | `feat/gr-bridged-error-taxonomy` … `feat/second-card-scaling-design` | upstream `900e2cf1` | `bf2c110c` … `0285288b` |
| U3 | `feat/docs-runtime-park-state` | upstream `900e2cf1` | `c6b054cc` |

Before sending any of them: rebase on the then-current upstream master and re-run the checks in each draft.
