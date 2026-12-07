# reports: regenerate kernel-module-codegen-validation.json from a real module build [M10]

Branch `feat/codegen-validation-regen` @ `b6914fc3`, on upstream `900e2cf1`. Also proposed upstream (`upstream-nvdriver/U1-codegen-validation-regen.md`).

## Summary

The report committed in #714 was generated without a built module: `"module_present": false`, `"passed": false`. It is regenerated here on `900e2cf1` with `NV_RS_KERNEL_IBT=1 make modules` against `linux-headers-7.0.0-44-generic` (Ubuntu 24.04 HWE). That kernel has RETPOLINE/RETHUNK/SLS and `CALL_PADDING` but no `CONFIG_X86_KERNEL_IBT`, so IBT was forced on:

- `passed: true`, `module_present: true`, `ibt_gate_enforced: true`;
- 522 data relocations to code, 0 targets without `endbr64`;
- largest stack frame 1016 bytes (limit 1024);
- no `memcpy`/`memset`/`memmove` from the Rust object, no GOT relocations.

The old stale patch was not reused: the format changed upstream.

## Provenance & Clean-Room Parity

- Evidence category: `[x] Static REA / disassembly` (the gate's own static checks on the built object) | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- Offline build only. No module was loaded and no GPU was touched.

## Validation Checklist

- [ ] `cargo fmt --all -- --check`: not run (no Rust change)
- [ ] `cargo clippy …`: not run (no Rust change)
- [ ] `cargo test --workspace`: not run (no Rust change)
- [x] `make modules` + `python3 tools/check_kernel_module.py`: built with IBT forced on (`build-ibt1.log`) and off (`build-ibt0.log`). The gate passed with `largest_stack` 1016 and 0 GOT/mem* calls
- [ ] `make -C src/nvidia audit-codegen` + `check_native_codegen.py`: not run
- [x] `NV_RS_KERNEL_IBT=1 python3 -m unittest tests/kernel-module-gate/test_gate_cases.py`: 14 tests OK; `test_kernel_archive.py`: 5 tests OK
- [ ] QEMU EDU guest tests: n/a (report regeneration only)
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only

## Acceptance evidence

`evidence/m10/`:

- both build logs;
- both JSON reports (ibt0 and ibt1);
- gate and archive test logs;
- `artifact-sha256.txt` (`nvidia_rs.ko` `e9a3f26d…`, `nv-rust.o_binary` `a6338cf8…`).

## Note for reviewers

The report records `unattributable_duplicate_names: 2`. That is the gate refusing to attribute two duplicate printed names, which is the intended behaviour. It is not a failure.

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
