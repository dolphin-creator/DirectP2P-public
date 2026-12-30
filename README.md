# DirectP2P

DirectP2P is a source-available C++/HIP library for push-oriented communication between NVIDIA and AMD GPUs. It provides a no-root GTT import facade and separate direct VRAM/rBAR benchmark paths, with archived RTX 3090 ↔ R9700 measurements.

> **Evidence status:** the hardware numbers below are archived measurements, not a new GPU validation. Each result keeps its harness, direction, memory placement, and measurement boundary. See [Performance evidence](docs/PERFORMANCE.md) for the full source register.

## Measured GPU-to-GPU results

| Path / metric | Archived result | Measurement conditions |
|---|---:|---|
| **SM→CU — direct AMD VRAM/rBAR** | **13.00–13.02 GB/s** | NVIDIA SM posted writes; 8 MiB, 645 µs internal duration, three `CHECK_OK` runs ([X51X3/Z1](docs/PERFORMANCE.md)) |
| **CU→SM — direct NVIDIA BAR1/VRAM** | **14.15 GB/s median** | AMD SM/CU posted writes; 16 MiB × 240, `bad=0`, link 16.0 GT/s ×8 ([Y2](docs/PERFORMANCE.md)) |
| **Push-push control exchange** | **2.42 µs RTT** | 8-byte word, five runs × 10,000, 10,000/10,000 integrity checks, zero errors ([X51Z](benchmarks/x51z/README.md)) |
| **Direct VRAM SEQ door** | **2.048 µs median** | NVIDIA→AMD direct path, 8,000-byte push, 1,400 + 1,400 tours with zero timeouts ([R22e](benchmarks/r22e/README.md)) |

The two bandwidth rows are directional posted-write measurements. They are not a claim that every path has the same latency or that remote reads are equally fast.

### GTT vs direct VRAM — matched P2PBAR curve

The strongest like-for-like archived comparison is the 2026-12-29 P2PBAR pair `092721` (GTT) and `092758` (Direct WA1). Both use `mixed`, `N=64`, `n_eval=64`, `viol=0`, and `badp_total=0`. The metric is `rt_ack`: NVIDIA source VRAM ready → ACK1, on the NVIDIA clock.

| Payload | GTT `rt_ack` | Direct VRAM/rBAR `rt_ack` | Direct reduction |
|---:|---:|---:|---:|
| 2,640 B | 38.912 µs | **15.360 µs** | 23.552 µs |
| 5,120 B | 40.960 µs | **17.408 µs** | 23.552 µs |
| 20,480 B | 46.080 µs | **22.528 µs** | 23.552 µs |

The direct JSON records `wa_is_gtt=false` and W_A/W_D placement `VRAM_rBAR`. The six sanitized JSON files, derived analysis, and analyzer are in [`results/curve_092721_092758/`](results/curve_092721_092758/). `rt_ack` is a protocol latency, not a pure PCIe bandwidth measurement; do not mix it with the control-RTT or bulk-throughput rows above.

For a bidirectional add-fused workload, archived P2PQUEEN run-B also measured **6.77 µs** for the FB tagged-last-line hybrid variant versus **12.36 µs** for GTT at 8,000 bytes. This is a hybrid path, not pure VRAM↔VRAM; see [the performance guide](docs/PERFORMANCE.md).

## Architecture

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/dp2p-transport-paths-dark.svg">
  <img src="docs/assets/dp2p-transport-paths.svg" alt="DirectP2P GTT and direct VRAM/rBAR transport paths" width="960">
</picture>

- **GTT façade:** an AMD GEM allocation in GTT is exported with PRIME and imported by the NVIDIA session with `importMode=1`. The high-level `dp2p::Link` façade is intentionally GTT-only.
- **Direct VRAM/rBAR:** dedicated benchmark paths use direct VRAM/rBAR or BAR apertures. They require an authorized target and the applicable privileges or patch; there is no silent GTT or host-memory fallback.
- **Push-oriented protocol:** the initiating side writes payload, doorbells, and acknowledgements; the peer observes its local memory rather than polling a remote location in the hot path.

See [Architecture](docs/ARCHITECTURE.md) for the C2 window layout, device identity rules, and component map.

## Use the included example

The repository includes `src/dp2p_test_e2e.cpp`, a C++ NVIDIA ↔ HIP AMD end-to-end example. On an authorized target with the CUDA/HIP toolchains, build the explicit GPU target:

```sh
make gpu
```

The existing example interface supports bulk copies, ping-pong, coexistence, and push-push. A target-side invocation template is:

```sh
cd build
DP2P_AMD_BDF='<amd-pci-bdf>' \
DP2P_AMD_RENDER_PATH='<amd-render-node>' \
DP2P_AMD_RENDER_MINOR='<amd-render-minor>' \
DP2P_NV_BDF='<nvidia-pci-bdf>' \
./dp2p_e2e --rounds=200 --bulk-mib=32 --coexist --keep=1 \
  --partner=./dp2p_partner
```

This is an example of the existing CLI, not a GPU run performed during packaging. The default path is GTT. For a direct VRAM/rBAR experiment, use the dedicated sources under [`benchmarks/`](benchmarks/README.md), not `importMode=0` in the high-level `Link` façade.

Useful existing flags:

- `--rounds=N`: NVIDIA↔AMD ping-pong rounds and RTT statistics.
- `--bulk-mib=N`: bulk CE copy and byte-for-byte integrity check.
- `--coexist`: run bulk traffic alongside ping-pong on separate channels when available.
- `--pp`: front-end push-push mode with the HIP/KFD partner; requires the corresponding partner setup.

## Integrate with inference and multi-GPU applications

DirectP2P transports buffers and synchronization; it does **not** include an inference-engine plugin. An engine adapter can use:

- `dp2p::Link` for the high-level GTT façade: `init`, `allocBuf`, `bulkCe`, `bulkSubmit`, `ceWait`, `send`, `wait`, and `close`.
- `dp2p::Session` for the lower-level NVIDIA-initiated path: `init`, `importWindow`, `allocBuf`, `copyAsync`, `wait`, `waitAll`, and `close`.

The engine remains responsible for allocator integration, device virtual addresses, stream ordering, and result integrity. See [Inference integration](INFERENCE_INTEGRATION.md) for the adapter boundary and configuration rules.

## Contribute

Contributions are welcome, especially Intel compatibility, additional GPU topologies, reproducible benchmark harnesses, and inference-engine adapters. Open an issue with the hardware, driver, memory placement, and measurement harness; do not claim compatibility without a real target run.

## Limits and evidence

- Hardware results are `validated_historical_not_rerun`; they are not a current certification of your machine.
- Direct VRAM/rBAR and privileged modes require an authorized setup. The high-level `Link` façade rejects non-GTT modes rather than silently substituting memory.
- CPU mock and analyzer tests are development checks, not GPU proof. CPU benchmark tables are intentionally not the main demonstration.
- Raw logs, device addresses, credentials, and deployment identifiers are excluded. See [Limitations](docs/LIMITATIONS.md), [Archived evidence](results/README.md), and [Exclusions](EXCLUSIONS.md).

## License

See [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md). The separately included NVIDIA patch has its own notices under [`nvidia/`](nvidia/README.md).
