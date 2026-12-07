# reports: regenerate kernel-module-codegen-validation.json from a real module build

## Summary

Refs #714. The committed `reports/kernel-module-codegen-validation.json` was generated without a built module: `"module_present": false`, `"passed": false`. This PR replaces it with the output of an actual `make modules` on `900e2cf1`.

The build used `linux-headers-7.0.0-44-generic` (Ubuntu 24.04 HWE). That kernel has `CONFIG_MITIGATION_RETPOLINE`, `RETHUNK` and `SLS`, and `CONFIG_CALL_PADDING=y`. It does not have `CONFIG_X86_KERNEL_IBT`, so the build used `NV_RS_KERNEL_IBT=1` to keep the IBT gate enforced. Result:

- `passed: true`, `module_present: true`, `module_checks_run: true`, `ibt_gate_enforced: true`;
- 522 data relocations to code, 0 targets without `endbr64`, 0 unresolved code targets;
- largest conservative stack frame 1016 bytes;
- no `memcpy`/`memset`/`memmove` calls from the Rust object, no GOT relocations;
- `unattributable_duplicate_names: 2`: the gate correctly refusing to attribute two duplicate printed names, not a failure.

## Provenance & Clean-Room Parity

- Evidence category: `[x] Static REA / disassembly` (the gate's static checks on the built object) | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- Report regeneration only. No source change. No module was loaded and no GPU was touched.

## Validation Checklist

- [ ] `cargo fmt --all -- --check`: not run, no Rust change
- [ ] `cargo clippy --workspace --all-targets -- -D warnings`: not run, no Rust change
- [ ] `cargo test --workspace`: not run, no Rust change
- [x] `make modules` + `python3 tools/check_kernel_module.py` (0 GOT, 0 `memcpy`/`memset`/`memmove`, 0 SIMD, stack `<= 1024` B): passed, largest stack 1016 B
- [ ] `make -C src/nvidia audit-codegen` + `python3 tools/check_native_codegen.py`: not run
- [x] `NV_RS_KERNEL_IBT=1 python3 -m unittest tests/kernel-module-gate/test_gate_cases.py` (14 OK) + `test_kernel_archive.py` (5 OK)
- [ ] QEMU EDU non-IOMMU & `--iommu` guest tests: n/a, no kernel C/adapter/DMA/lifecycle change
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only

Artifacts from the build: `nvidia_rs.ko` sha256 `e9a3f26d225b7a72f36106c0b3185116d21648eff070b9c690a5e31a0035f7c0`, `nv-rust.o_binary` sha256 `a6338cf8bbad8e7b0d8bff008bbdaa361aee3af917fb2916eb2b1b86eac1915f`.

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
