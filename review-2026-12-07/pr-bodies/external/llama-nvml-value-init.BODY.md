# HELD: ggml-org/llama.cpp - ggml-cuda: value-initialize nvmlDevice_t

**Status: HOLD. Do not open.** FINDINGS L1 (blocker): stock CUDA 13 almost certainly compiles the current `= nullptr`, since llama.cpp CI builds it with CUDA 13.5. The failure is most likely a local header-provenance problem from the flat-installed nvcc 13.0.88. Before anything else, run the four checks:

1. `nvcc --version`
2. `echo '#include <nvml.h>' | nvcc -E -x cu - | grep -m1 'nvml.h'`: which header was used
3. `grep -n 'nvmlDevice_t;' <that header>`
4. compile `probe-nullptr.cu` in a stock `nvidia/cuda:13.0.x-devel` image

Outcomes:

- **Stock image compiles `nullptr`:** drop this PR and fix the local include path. That is the expected outcome.
- **Stock image fails too:** use the body below. Replace the bracketed parts with the stock header line and the image tag.

Also before opening:

- llama.cpp AGENTS.md asks for duplicate-work checks: search open issues and PRs for `nvmlDevice_t`.
- A one-line change may be treated as busywork unless it fixes a real build break on a stock toolchain.
- The commit trailer must be `Assisted-by: Claude Code`, not `Co-authored-by`.
- The posted text must be ASCII only.

Base: `master @ c0bdc415`. Patch: the bundle's `llama/0001-nvmlDevice_t-value-init.patch` (the code change itself is correct; only its justification is unproven).

Corrected commit message:

```
ggml-cuda : value-initialize nvmlDevice_t handle

Assisted-by: Claude Code
```

---8<--- body to paste (ASCII only) ---8<---

## Overview

Value-initialize the NVML device handle in `ggml_cuda_init()` (the `should_use_fp32_acc` lambda, [ggml-cuda.cu#L368](https://github.com/ggml-org/llama.cpp/blob/c0bdc415ba4e845d6d26dc952148a2be50bd4201/ggml/src/ggml-cuda/ggml-cuda.cu#L368)): `nvmlDevice_t device = {};` instead of `= nullptr`. With [CUDA image/version], `nvml.h` declares `[stock header line]`, and `= nullptr` does not compile. `= {}` is valid for both a pointer typedef and a struct type. The handle is written by `nvmlDeviceGetHandleByPciBusId` before it is read, so behaviour does not change.

## Additional information

Reproduced in a stock `[nvidia/cuda:13.0.x-devel tag]` container with a one-file probe: `= nullptr` fails with `[error line]`, and `= {}` builds. Full `ggml-cuda` build with the change: [nvcc --version line], `CMAKE_CUDA_COMPILER_VERSION=[...]`.

## Requirements

- I have read and agree with the [contributing guidelines](https://github.com/ggml-org/llama.cpp/blob/master/CONTRIBUTING.md)
- AI usage disclosure: YES - an AI assistant (Claude Code) reviewed the change, reproduced the build, and drafted this description; I checked the result and take responsibility for it.

_Written with Claude Code_

---8<--- end of body ---8<---

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
