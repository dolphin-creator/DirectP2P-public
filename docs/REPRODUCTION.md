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

The first command builds and runs `test_dp2p_ce_mock`. The second runs the synthetic clock64/globaltimer analyzer test. The remaining commands reanalyze the sanitized archived JSON and write derived analysis files. They do not launch benchmarks or access GPU devices.

## GPU targets (not verified here)

`make gpu` is an explicit build target for the existing C++/HIP programs. It requires the target's CUDA/HIP toolchain and headers. It was not executed during this packaging pass. The separate NVIDIA patch and its reference procedures are documented in `nvidia/README.md`.

The end-to-end binary supports options including `--rounds`, `--bulk-mib`, `--coexist`, `--smoke`, `--iso`, `--pp`, and `--keep`. A deployment-specific example is in `README.md`; it is a template, not a validated run. The default `importMode=1` is the GTT path. `importMode=0`/`--escape` is privileged and is not included as a validated or reproduced path.

## Evidence analysis conventions

- `clock_ab_112748`: raw per-turn samples are present; median, percentile, closure, and clock64 conversion can be recomputed.
- `opt_ab_101459` and `curve_092721_092758`: sanitized summaries are present; their derived reports can be regenerated, but missing per-turn raw samples prevent independent latency reconstruction.
- `p2pbar_curve_warm_4_wa1_105945`: one sanitized summary is present and is labelled indicative, not independently recomputed.
- `results/historical_validated.json`: historical hardware reports are included as summary evidence only; they were not rerun.

No command in this section performs root/sudo, reboot, publication, or modification of the private source repository.
