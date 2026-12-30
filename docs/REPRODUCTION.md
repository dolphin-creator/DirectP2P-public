# Reproduction

## CPU-only commands (verified in this packaging pass)

Run from the package root. `BUILD_DIR` may be any writable build directory; no GPU is needed.

```sh
make test BUILD_DIR=build
python3 results/clock_ab_112748/test_analyze_clock_ab.py
python3 results/clock_ab_112748/analyze_clock_ab.py \
  results/clock_ab_112748 build/CLOCK_AB_ANALYSIS.json
python3 results/opt_ab_101459/analyze_opt_ab.py
python3 results/curve_092721_092758/analyze_baseline.py \
  results/curve_092721_092758
```

`make test` builds and runs the CPU mock, link/session lifecycle tests, and keeper lifecycle tests. The other commands run the synthetic clock64/globaltimer analyzer test and reanalyze sanitized archived JSON. None of these commands launches a GPU benchmark or accesses a GPU device.

## Benchmark configuration

The public benchmark sources use caller-supplied configuration rather than private deployment values:

```sh
export DP2P_AMD_BDF='<AMD_BDF>'
export DP2P_AMD_RENDER_MINOR='<AMD_RENDER_MINOR>'
export DP2P_NV_BDF='<NV_BDF>'
export DP2P_NV_DEVICE_INDEX='<optional-NVIDIA-device-index>'
export DP2P_WORKDIR="$PWD/work"
export DP2P_TINYGRAD_PATH='<optional-tinygrad-checkout>'
```

`DP2P_HEALTH_URL` is optional and disabled when unset. `DP2P_AMD_RENDER_MINOR` is required by KFD partner programs that need an explicit render minor; `DP2P_NV_DEVICE_INDEX` defaults to `0`. `NVCC` defaults to `nvcc`. See `benchmarks/README.md` for the source map and per-directory historical summaries.

Direct VRAM/rBAR and escape-based modes require an authorized target, appropriate privileges, and the applicable X51 patch where required. They do not fall back to GTT or host memory. No root helper script is included or required by the CPU checks.

## GPU build and runtime targets

`make gpu` is an explicit build target for the existing C++/HIP programs. It requires the target's CUDA/HIP toolchain and headers. A clean build was verified on an authorized target for commit `e1df971`; the final commit requires a clean rebuild. Runtime P2P remains unvalidated until it is actually executed and recorded. The separate NVIDIA patch and its reference procedures are documented in `nvidia/README.md`.

The end-to-end binary supports options including `--rounds`, `--bulk-mib`, `--coexist`, `--smoke`, `--iso`, `--pp`, and `--keep`. The default `importMode=1` is the GTT path. The high-level `Link` façade rejects `importMode=0`; use the dedicated benchmark sources for an authorized Direct VRAM/rBAR experiment.

## Evidence analysis conventions

- `clock_ab_112748`: raw per-turn samples are present; median, percentile, closure, and clock64 conversion can be recomputed.
- `opt_ab_101459` and `curve_092721_092758`: sanitized summaries are present; their derived reports can be regenerated, but missing per-turn raw samples prevent independent latency reconstruction.
- `p2pbar_curve_warm_4_wa1_105945`: one sanitized summary is present and is labelled indicative, not independently recomputed.
- `results/historical_validated.json`: historical hardware reports are included as summary evidence only; they were not rerun.

No command in this section performs root/sudo, reboot, publication, or modification of the private source repository.
