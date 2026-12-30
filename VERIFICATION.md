# Verification report

Status: CPU packaging checks passed. Public commit `e1df97150f52251116592699d37fca3c7e18fdc8` has a clean GPU build and functional GTT smoke/ping-pong evidence. The release commit is validated from a clean clone before publication; its final hash and results are recorded in the GitHub release notes. Historical hardware results remain archived evidence, not a new certification.

## Executed CPU checks

The following commands were run from the package root with a writable scratch build directory:

| Check | Result | Evidence |
|---|---|---|
| `make test BUILD_DIR=<scratch>` | Exit `0`; `AUTOTEST_MOCK_OK`, `LINK_LIFECYCLE_TESTS_OK`, `KEEPER_LIFECYCLE_TESTS_OK` | `verification/mock_test.log`, `verification/lifecycle_test.log`, `verification/keeper_test.log` |
| `python3 results/clock_ab_112748/test_analyze_clock_ab.py` | Exit `0`; `ANALYZE_CLOCK_AB_OK` | `verification/analyzer_test.log` |
| `python3 results/clock_ab_112748/analyze_clock_ab.py results/clock_ab_112748 <output>` | Exit `0`; 4 files, 2 pairs, 0 skipped; zero closure residuals | `verification/clock_analysis.log` |
| `python3 results/opt_ab_101459/analyze_opt_ab.py` | Exit `0`; 14 valid files, 832 exchanges; 1,024 ns quantum check passed | `verification/opt_analysis.log` |
| `python3 results/curve_092721_092758/analyze_baseline.py results/curve_092721_092758` | Exit `0` | `verification/baseline_analysis.log` |
| `g++ -std=c++17 -Isrc -fsyntax-only` for `dp2p_ce.cpp`, `dp2p_link.cpp`, `dp2p_test_e2e.cpp`, and `test_dp2p_ce_mock.cpp` | Exit `0` | `verification/cpp_syntax.log` |
| Python `py_compile` for the public benchmark scripts | Exit `0` | `verification/benchmark_py_compile.log` |

The lifecycle suite checks repeated failed initialization and descriptor cleanup. The keeper suite checks double start/stop, cleanup after failures, explicit CUDA ordinal selection, and startup error propagation using `tests/fake_cuda/cuda_runtime.h`. The mock multi-card fixtures check `/dev/nvidiaN` minor selection while keeping the RM instance distinct, and the mono-GPU fixture rejects a mismatched requested minor.

The CPU mock build emitted non-fatal unused-parameter warnings for `slot` and `fd`. Normalized logs remove absolute build paths without changing test results.

## GPU build check on an authorized target

A clean clone of the public repository was built on an authorized GPU target at commit `e1df97150f52251116592699d37fca3c7e18fdc8`, using the target's CUDA 12.6 and ROCm 7.2.4 toolchains:

```sh
export PATH='<cuda-bin>:<hip-bin>:$PATH'
export HIPCC='<hipcc>'
export NVCC='<nvcc>'
make test BUILD_DIR=<scratch>/build
make gpu BUILD_DIR=<scratch>/build
```

Observed results: `CPU_RC=0`, `GPU_RC=0`, and executable `dp2p_e2e`, `dp2p_partner`, and `pingpong_amd_z` binaries were present. The build emitted non-fatal unused-parameter and HIP `nodiscard` warnings. This was a compilation check only; the separate functional GTT runtime checks are documented below and do not validate Direct VRAM/rBAR.

That build predates the current local CPU mock fix and documentation changes. The release commit is built again from a clean clone before publication. The old mock also revealed why the device-probe fix was necessary: on a target with an NVIDIA control device present, it skipped T1.

## Functional GTT runtime checks on commit `e1df971`

Two separate functional checks were run on the authorized target with the GPU lock held and without root or service changes:

- Bulk integrity smoke, 4 MiB: `VERDICT SMOKE=OK`, `SMOKE_RC=0`, `bad=0`.
- Ping-pong, 20 rounds: `PP_ERR=0`, `AMD_ERR=0`, `AMD_ST=1`, `AMD_TOUT=0`, `VERDICT E2E=OK_0_ERREUR`, `CLOSE_CLEAN`, exit `0`.

These checks validate functional GTT copy/protocol behavior only. The NVIDIA link remained at `2.5 GT/s PCIe`, the 3090 was in P8, and AMD was in DPM auto; no result from this state is presented as maximum performance. Lock release and absence of residual `dp2p_e2e`/`dp2p_partner` processes were checked after each run. Direct VRAM/rBAR remains a separate, historical benchmark path.

## Archived clock64 results

The existing sanitized clock64 analysis records median `rt_ack` values of **5.105 µs at 4 bytes** and **22.686 µs at 20,480 bytes**. These are historical archived measurements, not newly executed GPU benchmarks. The analyzer's pair output contains clock64-minus-globaltimer deltas; those deltas are not absolute latency measurements.

## Environment and unvalidated paths

- The HIP build was verified on an authorized target for commit `e1df971`; the release commit is checked with the same clean rebuild before publication. The earlier HIP header-unavailability log describes the packaging environment only.
- No Direct VRAM/rBAR runtime validation, direct/privileged escape run, push-push run, multi-channel run, long-run stability run, real multi-GPU run, real CUDA keeper run, installation, module loading, rollback, or live link restoration check was performed. The separate GTT smoke and ping-pong checks above are functional checks only.
- No root/sudo, reboot, driver change, service change, or private-repository modification was performed. SSH was used only for the authorized clean build and validation on the target.
- The NVIDIA patch identity and applicability were checked separately; see `nvidia/VERIFICATION.md` and `nvidia/TEST_MATRIX.md`.

## Confidentiality and redistribution checks

The final automated scan and manifest are recorded in `MANIFEST.json` and `verification/report.json`. The final manifest contains 119 payload entries and excludes itself; all 34 JSON files parse successfully. Each entry has a machine-readable `rights_scope` classification; mixed files list third-party components and notice references. The package excludes private Git history, credentials, private absolute paths, hardcoded deployment PCI BDFs (apart from four documented null test placeholders), proprietary binaries, compiled kernel modules, raw hardware-campaign logs, and Radiance integration. Third-party portions are identified in `THIRD_PARTY_NOTICES.md` and `rights_scope`; their own notices remain controlling and are not replaced by the manifest.
