# DirectP2P

DirectP2P is an experimental C++/HIP source package for direct communication between NVIDIA and AMD GPUs. This repository contains the original DirectP2P userspace implementation, the AMD partner programs, the separate NVIDIA X51 v5b kernel patch, reproducible CPU checks, sanitized archived experimental results, and technical documentation.

## Included components

- `src/`: DirectP2P core, NVIDIA session/CE implementation, AMD/GEM façade, HIP partners, end-to-end example, and CPU mock.
- `nvidia/`: comment-sanitized public form of the X51 v5b patch, upstream provenance, expected srcversions reference, license notices, and build/install/restoration documentation.
- `results/`: 25 sanitized JSON evidence files and CPU analyzers. Historical hardware results are labelled separately from newly executed checks.
- `docs/`: architecture, reproduction, validation, and limitations notes in English.
- `LICENSE`, `LICENSE-commercial.md`, `CLA-ICLA.md`, `CLA-CCLA.md`, `EXISTING_WORKS_GRANT.md`, `NOTICE.md`, and `THIRD_PARTY_NOTICES.md`.

## Validation status

- The CPU mock and the archived-data analyzer checks are executed and documented in `VERIFICATION.md`.
- Historical GPU results are preserved as archived evidence; they are not represented as a new GPU certification.
- The NVIDIA patch identity and applicability were checked locally. Compilation, installation, module loading, restoration, and a new GPU P2P run were not performed during packaging. See `nvidia/TEST_MATRIX.md` and `docs/VALIDATION.md` for the exact limits.
- No proprietary NVIDIA binary, `libcuda`, compiled `.ko`, or Radiance integration is included.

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

## GPU reproduction

`make gpu` builds the existing C++/HIP programs when the target CUDA/HIP toolchains and headers are available. It was not executed in this packaging environment. Deployment-specific device identifiers must be supplied by the caller; see `docs/REPRODUCTION.md`.

The NVIDIA patch is separate from the DirectP2P core. Follow `nvidia/README.md` for the exact upstream commit, patch verification, and the reference build/install/restoration procedures. Those procedures require an authorized target and maintenance window and are not represented as already executed.

## Licenses and redistribution

The DirectP2P Community License and the separate Commercial License apply only to the DirectP2P-authored material identified in `NOTICE.md` and `MANIFEST.json`, to the extent the rights holder controls the necessary rights. Third-party components retain their own licenses and notices. No DirectP2P license relicenses NVIDIA, Linux UAPI, AMD/ROCm, or other third-party material.

See `THIRD_PARTY_NOTICES.md` for the actual included references and the preservation requirements. Components without a redistributable license are excluded.
