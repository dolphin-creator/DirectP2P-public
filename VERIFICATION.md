# Verification report

Status: CPU packaging checks passed; GPU build, installation, and runtime P2P validation were not performed. Historical hardware results are labelled as archived evidence, not as a new certification.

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

## Archived clock64 results

The existing sanitized clock64 analysis records median `rt_ack` values of **5.105 µs at 4 bytes** and **22.686 µs at 20,480 bytes**. These are historical archived measurements, not newly executed GPU benchmarks. The analyzer's pair output contains clock64-minus-globaltimer deltas; those deltas are not absolute latency measurements.

## Environment and unvalidated paths

- HIP syntax checking could not run because `hip/hip_runtime.h` is unavailable; see `verification/hip_syntax_unavailable.log`. No HIP build is claimed.
- No GPU build, GPU benchmark, direct/privileged escape run, push-push run, multi-channel run, real multi-GPU run, real CUDA keeper run, installation, module loading, rollback, or live link restoration check was performed.
- No SSH, root/sudo, reboot, driver change, service change, or private-repository modification was performed during this packaging pass.
- The NVIDIA patch identity and applicability were checked separately; see `nvidia/VERIFICATION.md` and `nvidia/TEST_MATRIX.md`.

## Confidentiality and redistribution checks

The final automated scan and manifest are recorded in `MANIFEST.json` and `verification/report.json`. The final manifest contains 108 payload entries and excludes itself; all 34 JSON files parse successfully. The package excludes private Git history, credentials, private absolute paths, hardcoded deployment PCI BDFs (apart from four documented null test placeholders), proprietary binaries, compiled kernel modules, raw hardware-campaign logs, and Radiance integration. Third-party source and notices are retained as documented in `THIRD_PARTY_NOTICES.md`.
