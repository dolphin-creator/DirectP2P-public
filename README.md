# DirectP2P

DirectP2P is an experimental C++/HIP source package for direct P2P communication between NVIDIA RTX 3090 and AMD R9700 GPUs. This repository contains the original DirectP2P userspace implementation, curated benchmark sources for GTT and Direct VRAM/rBAR experiments, the separate NVIDIA X51 v5b kernel patch, reproducible CPU checks, sanitized archived results, and technical documentation. It is not a hardware certification or a production deployment guide.

## Included components

- `src/`: DirectP2P core, NVIDIA session/CE implementation, AMD/GEM façade, HIP partners, end-to-end example, CPU mock, and lifecycle regression tests.
- `benchmarks/`: parameterized sources for the P2PBAR, R22e, X51V, X46b, Z2, and X51Z experiments, with provenance and historical-result summaries.
- `nvidia/`: comment-sanitized public form of the X51 v5b patch, upstream provenance, expected srcversions reference, license notices, and build/install/restoration documentation.
- `results/`: sanitized JSON evidence files and CPU analyzers. Historical hardware results are labelled separately from newly executed checks.
- `docs/`: architecture, reproduction, validation, and limitations notes in English.
- `LICENSE`, `LICENSE-commercial.md`, `CLA-ICLA.md`, `CLA-CCLA.md`, `EXISTING_WORKS_GRANT.md`, `NOTICE.md`, and `THIRD_PARTY_NOTICES.md`.

## Hardware focus: RTX 3090 ↔ R9700

The historical DirectP2P campaign focused on direct communication between an NVIDIA RTX 3090 and an AMD R9700, including GTT and Direct VRAM/rBAR benchmark paths. The public package preserves the parameterized sources and sanitized campaign summaries for those experiments.

These hardware results are archived evidence, not a new GPU run or certification of this public candidate. See `docs/VALIDATION.md` and `VERIFICATION.md` for the exact validation limits.

## Validation status

- `make test` runs the CPU mock, link/session lifecycle, and keeper lifecycle suites. The lifecycle tests cover repeated failed initialization, descriptor cleanup, and keeper startup/error handling with a fake CUDA runtime.
- The archived-data analyzer checks are executed and documented in `VERIFICATION.md`.
- Historical GPU results are preserved as archived evidence; they are not represented as a new GPU certification or as results rerun during packaging.
- The NVIDIA patch identity and applicability were checked locally. Compilation, installation, module loading, restoration, and a new GPU P2P run were not performed during packaging. See `nvidia/TEST_MATRIX.md` and `docs/VALIDATION.md` for the exact limits.
- HIP is not available in the packaging environment. No HIP build or GPU benchmark is claimed as newly validated.
- No proprietary NVIDIA binary, `libcuda`, compiled `.ko`, or Radiance integration is included.

## Lifecycle and device-selection fixes

The local public candidate includes idempotent `Link`/`Session` cleanup, explicit keeper startup errors, and a distinct CUDA ordinal for the keeper. `devPath` selects an XCARD entry by `/dev/nvidiaN` and `minor_number`; `deviceId` remains the RM instance used for `CL_DEVICE_0`. These are CPU-tested design corrections, not a claim that a multi-GPU hardware path has been rerun.

The high-level `Link` façade is GTT-only. A request for `importMode=0` is rejected explicitly; Direct VRAM/rBAR experiments must use their dedicated benchmark sources and an authorized target. There is no silent fallback from direct mode to GTT or host memory.

## CPU quick start

From the repository root:

```sh
make test BUILD_DIR=build
python3 results/clock_ab_112748/test_analyze_clock_ab.py
python3 results/clock_ab_112748/analyze_clock_ab.py \
  results/clock_ab_112748 build/CLOCK_AB_ANALYSIS.json
python3 results/opt_ab_101459/analyze_opt_ab.py
python3 results/curve_092721_092758/analyze_baseline.py \
  results/curve_092721_092758
```

These commands do not access a GPU. They build the CPU mock and reanalyze the archived JSON evidence.

## Benchmarks and historical experiments

See `benchmarks/README.md` for the source map, environment variables, and reproduction limits. The benchmark directories contain source code and concise historical summaries, not raw operational logs. Device BDFs, AMD render minors, NVIDIA device indices, work directories, optional health URLs, and toolchain paths are supplied by the caller. Root helper scripts, raw address-bearing logs, legacy operational analyzers, and unvalidated experimental material are excluded; see `EXCLUSIONS.md`.

The historical P2PBAR, R22e, X51V, X46b, Z2, and X51Z summaries are marked `validated_historical_not_rerun` where applicable. A historical result is not evidence that the current public candidate has been run on the same hardware.

## GPU reproduction

`make gpu` builds the existing C++/HIP programs when the target CUDA/HIP toolchains and headers are available. It was not executed in this packaging environment. Deployment-specific device identifiers must be supplied by the caller; see `docs/REPRODUCTION.md` and `benchmarks/README.md`.

The NVIDIA patch is separate from the DirectP2P core. Follow `nvidia/README.md` for the exact upstream commit, patch verification, and the reference build/install/restoration procedures. Those procedures require an authorized target and maintenance window and are not represented as already executed.

## Licenses and redistribution

The DirectP2P Community License and the separate Commercial License apply only to the DirectP2P-authored material identified in `NOTICE.md` and `MANIFEST.json`, to the extent the rights holder controls the necessary rights. Third-party components retain their own licenses and notices. No DirectP2P license relicenses NVIDIA, Linux UAPI, AMD/ROCm, or other third-party material.

See `THIRD_PARTY_NOTICES.md` for the actual included references and the preservation requirements. Components without a redistributable license are excluded.
