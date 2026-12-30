# DirectP2P

DirectP2P is an experimental C++/HIP source package for direct peer-to-peer communication between NVIDIA RTX 3090 and AMD R9700 GPUs. It contains the DirectP2P userspace implementation, curated GTT and Direct VRAM/rBAR benchmark sources, a separate NVIDIA X51 v5b source patch, reproducible CPU checks, sanitized archived results, and technical documentation. It is a research and evaluation package, not a production deployment guide or a hardware certification.

## What problem it solves

A conventional host-staged path copies a payload into system memory, transfers it, and copies it back. DirectP2P can instead import a peer allocation and address a GPU/GTT window through DMA-buf, using copy-engine copies or a HIP partner.

This is not a blanket “no host memory” claim. The included GTT façade allocates an AMD GEM allocation in the GTT domain, exports it with PRIME, and imports it with `importMode=1`. It also allocates system-memory staging buffers for protocol signaling, and the bulk example copies between NVIDIA system memory and the imported window. Record the actual memory path for every integration.

The high-level `Link` façade rejects `importMode=0`; Direct VRAM/rBAR experiments use separate benchmark sources. There is no silent fallback from direct mode to GTT or host memory. No matched DirectP2P-versus-system-RAM comparison is included, so this repository does not claim a performance advantage over host staging.

## Hardware and memory paths

| Path | Included interface | Evidence status |
|---|---|---|
| GTT | `Link` or `Session` with `importMode=1`; AMD GEM in GTT, PRIME export, NVIDIA import | CPU mock and lifecycle tests; functional GTT smoke and 20-round ping-pong passed on `e1df971`; release commit checked before publication |
| Direct VRAM/rBAR | dedicated benchmark sources and the separate X51 source patch | archived historical evidence; an authorized target and applicable privileges/patch are required |
| Other GPUs or Intel | no compatibility claim | not claimed |

The historical hardware focus is NVIDIA RTX 3090 ↔ AMD R9700 communication. The NVIDIA patch is separate from the DirectP2P core; its presence does not mean that it was compiled, installed, loaded, or rolled back during packaging.

### Diagrams and evidence scope

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/dp2p-architecture-dark.svg">
  <img src="docs/assets/dp2p-architecture.svg" alt="DirectP2P GTT import path from AMD R9700 through PRIME and the DirectP2P GTT window to NVIDIA RTX 3090" width="960">
</picture>

The architecture diagram shows the GTT import path only. It does not show or validate Direct VRAM/rBAR.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/dp2p-bulk-throughput-dark.svg">
  <img src="docs/assets/dp2p-bulk-throughput.svg" alt="Archived standalone 32 MiB bulk throughput in both directions" width="960">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/dp2p-pingpong-rtt-dark.svg">
  <img src="docs/assets/dp2p-pingpong-rtt.svg" alt="Archived ping-pong round-trip latency range with and without keeper" width="960">
</picture>

These SVG charts are documentation, not new measurements. Historical Direct VRAM/rBAR evidence and current functional GTT validation are separate evidence classes. No result obtained at 2.5 GT/s is presented as maximum performance.

## Archived hardware evidence

The following values come from `results/historical_validated.json` and `docs/VALIDATION.md`. They are labelled `validated_historical_not_rerun`: they are historical measurements, not new measurements of this public candidate.

| Archived experiment | Archived value | Scope |
|---|---|---|
| C++ NVIDIA ↔ HIP AMD ping-pong, 200 rounds | RTT median 17.3–18.6 µs with keeper; about 31 µs without | Round-trip latency for a specific historical harness and driver stack, not one-way latency |
| CE integrity, 256 KiB through 32 MiB | `bad=0/8388608` at each tested size | Historical integrity report, not a current integrity certification |
| Standalone 32 MiB bulk (`33554432` bytes) | `vw_gbps=11.26`; `ws_gbps=6.91`; `bad=0` | Directional rates for a specific historical link and configuration |
| Bulk + ping-pong coexistence, 200 rounds | `VERDICT E2E=OK_0_ERREUR` | The archived 1000-round coexistence reconfirmation was not completed |
| GTT 64 MiB import | `INIT_OK`, `importMode=1` | Historical import report only |

In the bundled end-to-end harness, `vw` means system memory → imported window and `ws` means imported window → system memory (`src/dp2p_test_e2e.cpp`). These rates must not be compared as like-for-like with other harnesses, link widths, payload conventions, or memory placements. See `metrics_inventory.md` for the source of every value.

## Build and test

### CPU-only checks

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

These commands build and run the CPU mock, link/session lifecycle tests, and keeper lifecycle tests with a fake CUDA runtime. The analyzer commands test and reanalyze archived JSON evidence. They do not access a GPU device or launch a GPU benchmark. See `VERIFICATION.md` for the packaging evidence and warnings.

### GPU build and smoke path

`make gpu` builds the existing C++/HIP programs when the target CUDA/HIP toolchains and headers are available. A successful build is not a runtime P2P validation; see `VERIFICATION.md` for the current status.

```sh
make gpu BUILD_DIR=build
```

On an authorized target, supply the deployment identifiers explicitly and run the bulk integrity smoke path:

```sh
export DP2P_AMD_RENDER_PATH='<AMD_RENDER_NODE>'
export DP2P_AMD_BDF='<AMD_PCI_BDF>'
export DP2P_NV_BDF='<NVIDIA_PCI_BDF>'
./build/dp2p_e2e --smoke --bulk-mib=32 --keep=0
```

`Link` requires the AMD render path and BDF; `DP2P_NV_BDF` is used for link observation. On commit `e1df971`, this smoke path passed with `bad=0`; the release commit is rebuilt and checked before publication. This smoke path is not a ping-pong test or an inference-engine test, and it does not validate Direct VRAM/rBAR.

## Integrating with inference engines

See `INFERENCE_INTEGRATION.md` for the actual C++ interfaces, memory-path constraints, adapter responsibilities, and validation checklist. The repository contains no inference-engine plugin and no engine-specific integration has been validated.

## Limitations and non-claims

- CPU checks do not validate GPU build/run, Direct VRAM/rBAR, privileged escape, push-push, multi-channel/coexistence, long-run stability, real multi-GPU selection, real keeper, or inference-engine/Radiance integration. Functional GTT smoke and ping-pong evidence on `e1df971` is separate and does not certify those paths.
- The high-level `Link` façade rejects direct mode instead of silently substituting GTT or host memory.
- Archived summaries have different evidence quality. Only the clock campaign contains raw per-turn samples suitable for independent latency reconstruction; other archived campaigns are summaries unless their source says otherwise.
- The NVIDIA X51 v5b patch has its own provenance and notices. Compilation, installation, module loading, restoration, and functional P2P verification were not performed during packaging. No proprietary NVIDIA binary, `libcuda`, or compiled kernel module is included.
- No Intel compatibility, stock-driver generalization, or inference-performance claim is made.

## Licenses and redistribution

The DirectP2P Community License and the separate Commercial License apply only to the DirectP2P-authored material identified in `NOTICE.md` and `MANIFEST.json`, to the extent the rights holder controls the necessary rights. Third-party components retain their own licenses and notices. No DirectP2P license relicenses NVIDIA, Linux UAPI, AMD/ROCm, or other third-party material.

`MANIFEST.json` classifies each file with `rights_scope.category`: `directp2p_core`, `directp2p_documentation`, `public_benchmark`, `independent_adapter`, `third_party`, `separate_nvidia_patch`, or `excluded_from_directp2p_license`. Mixed files also list `third_party_components` and a `notice_ref`. This index makes the scope machine-readable; it does not replace `LICENSE`, `LICENSE-commercial.md`, `NOTICE.md`, or `THIRD_PARTY_NOTICES.md`.

The Community License permits only the uses defined as `Permitted Use`. Commercial Production Use requires a separate written commercial license, including direct, indirect, embedded, hosted, managed, or behind-the-scenes use through an integrator. See `LICENSE` and `LICENSE-commercial.md` for the exact terms.

See `THIRD_PARTY_NOTICES.md` for the actual included references and the preservation requirements. Components without a redistributable license are excluded.

## More documentation and contributing

- `docs/ARCHITECTURE.md`, `docs/REPRODUCTION.md`, `docs/VALIDATION.md`, and `docs/LIMITATIONS.md`
- `benchmarks/README.md` and the per-experiment benchmark readmes
- [Inference-engine integration guide](INFERENCE_INTEGRATION.md)
- [Metrics inventory](metrics_inventory.md)
- [Contributing guide](CONTRIBUTING.md)
- Issue templates: `.github/ISSUE_TEMPLATE/bug_report.md` and `.github/ISSUE_TEMPLATE/feature_request.md`
