# Architecture

## Scope

This repository contains the core DirectP2P implementation, curated benchmark sources, and the AMD components needed by the existing C++/HIP harness. It does not include Radiance integration, proprietary binaries, root helper scripts, or legacy duplicate prototypes. A comment-sanitized public form of the NVIDIA X51 v5b kernel patch is included separately under `nvidia/` with its own notices and provenance.

## Components

| Path | Role | Execution status in this package |
|---|---|---|
| `src/dp2p_ce.cpp`, `src/dp2p_ce.hpp` | NVIDIA RM session, CE channels, window import, buffers, semaphores, teardown | Functional source; not run on GPU here |
| `src/dp2p_link.cpp`, `src/dp2p_link.hpp` | `dp2p::Link` GTT façade, GEM/PRIME import, partner process management, optional link keeper | Functional source; CPU lifecycle tests run |
| `src/dp2p_partner.cpp` | HIP partner for the C2 protocol | Functional source; not built/run here |
| `src/pingpong_amd_z.cpp` | HIP/KFD push-push partner | Functional source; not built/run here |
| `src/dp2p_test_e2e.cpp` | End-to-end smoke, ping-pong, bulk, and coexistence example | Functional example; not run on GPU here |
| `src/test_dp2p_ce_mock.cpp` | CPU mock with injected I/O operations and multi-card fixtures | Executed in verification |
| `src/test_dp2p_link_lifecycle.cpp` | Descriptor lifecycle and early-return regression tests | Executed in verification |
| `src/test_dp2p_keeper.cpp` | Keeper startup, idempotence, CUDA ordinal, and error propagation tests with fake CUDA | Executed in verification |
| `benchmarks/` | Parameterized P2PBAR, R22e, X51V, X46b, Z2, and X51Z sources and historical summaries | Sources only; no new GPU run |

## Data path

The default façade path uses an AMD GEM allocation in the GTT domain (`0x2`), exports it with PRIME, and imports the resulting descriptor into the NVIDIA session with `importWindow`. The partner uses the imported window for the C2 handshake and payload exchange. The implementation is push-oriented: the initiating side writes doorbells/ACK words and payload; it does not poll a remote memory location as the hot-path arbitration mechanism.

Direct VRAM/rBAR benchmark paths are separate from the GTT façade. They must not be inferred from the façade's GTT allocation or from an arbitrary GTT-to-direct substitution.

The C2 window layout is fixed by the partner protocol:

| Offset (32-bit words) | Meaning |
|---:|---|
| `0` (`SEQ`) | sequence/doorbell word |
| `1` (`ACK`) | acknowledgement word |
| `2..257` (`NVPAY`) | NVIDIA payload area |
| `258..513` (`ADPAY`) | AMD payload area |
| `514` (`AERR`) | error status |
| `515` (`AST`) | AMD status |
| `516` (`ATOUT`) | timeout status |
| `517` (`ACYC`) | cycle/status word |
| `>=600` | reserved by the protocol |

The protocol layout and ordering must not be changed when adapting deployment identifiers.

## Device identities and deployment configuration

Three identifiers are deliberately distinct:

- RM `deviceId`/`nvDeviceId`: the RM instance used for `CL_DEVICE_0`.
- `/dev/nvidiaN` and XCARD `minor_number`: select the physical card entry for the import path.
- `cudaDevice`: the thread-local CUDA ordinal used by the link keeper; it is independent of the RM instance.

Public copies replace baked-in deployment PCI identifiers with explicit configuration:

- `DP2P_AMD_BDF`: AMD PCI BDF, or pass it as the partner argument.
- `DP2P_AMD_RENDER_PATH`: AMD render node used for GEM/PRIME.
- `DP2P_AMD_RENDER_MINOR`: AMD render minor required by `pingpong_amd_z` for KFD import.
- `DP2P_NV_BDF`: NVIDIA link observation or CUDA device selection where supported.
- `DP2P_WORKDIR`, `DP2P_TINYGRAD_PATH`, and optional `DP2P_HEALTH_URL`: benchmark output, dependency, and optional health-check configuration.

These settings are deployment inputs, not validated defaults. No device address is stored in the sanitized JSON evidence.

## Functional source, CPU mock, and unvalidated paths

`src/test_dp2p_ce_mock.cpp` is a CPU-only mock: it injects fake I/O operations and checks status handling, missing devices, missing escape support, privilege errors, timeouts, recovery, and multi-card selection fixtures. It is not evidence that a GPU link works.

The following paths remain explicitly unvalidated **as new GPU runs in this package**: GPU compilation and execution, `--escape`/privileged mode, push-push and producer/consumer variants, multi-channel/coexistence runs, real keeper behavior, real multi-GPU runs, and any Radiance integration. Historical archived results for direct-VRAM/rBAR placement are labelled separately in `results/` and `benchmarks/`; they are not a new GPU certification.
