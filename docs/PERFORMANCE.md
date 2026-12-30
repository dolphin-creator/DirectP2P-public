# DirectP2P performance evidence

This document collects archived hardware measurements used in the README. It is not a new benchmark campaign. The results were obtained on an RTX 3090 ↔ R9700 setup and are labelled `validated_historical_not_rerun` unless a public sanitized artifact says otherwise.

## How to read the numbers

Different experiments measure different things. A control-word round trip, an ACK latency, a push duration, and a bulk bandwidth are not interchangeable. Keep the direction, memory placement, payload, sample count, link state, and clock domain attached to each number.

The public package contains sanitized JSON for selected campaigns. Other rows below are concise summaries of archived reports; their raw operational logs and device identifiers are not redistributed.

## Headline measurements

### X51X3 and Z1 — direct bandwidth

Archived X51X3 root-sealed results and the Z1 analysis report **13.00–13.02 GB/s** for NVIDIA SM posted writes to AMD VRAM rBAR. The cited run used 8 MiB, an internal duration of 645 µs, `u32`/`v4` and `wb`/`wt` variants, three runs, and `CHECK_OK`. Z1 also reports a 3.54 GB/s remote-read result on the same target, which is why the application guidance is to push rather than make remote reads the hot path.

### CU→SM direct bandwidth

Archived Y2 results report **14.15 GB/s median** for AMD SM/CU posted writes to the NVIDIA BAR1/VRAM path: 16 MiB × 240 repetitions, `bad=0`, and a 16.0 GT/s ×8 link for the measurement window. X54 independently reports 14.17 GB/s sustained and 14.20 GB/s in a specific heater/configuration arm; these are different runs, not a new matched A/B.

### X51Z — push-push control latency

X51Z measured a **2.42 µs FIE mean round trip** for an 8-byte cross-vendor push-push control word. The archived protocol uses W_A in GTT and W_B in NVIDIA framebuffer memory, with local polling on each side. It had five runs of 10,000 rounds, 10,000/10,000 integrity checks, and zero errors. It is not a pure VRAM↔VRAM latency measurement.

### R22e — direct VRAM push and SEQ door

R22e v3 reports an 8,000-byte direct-VRAM push of **4.096 µs median** (p95 5.12 µs) and a separate **SEQ door** of **2.048 µs median**, minimum 1.024 µs. The door is flag-emitted → acknowledgement-read on one NVIDIA clock. The archived run completed 1,400 SEQ + 1,400 PIPE tours with zero timeouts. The push and door have different measurement perimeters.

### P2PQUEEN — bidirectional add-fused comparison

P2PQUEEN run-B reports a **6.77 µs** bidirectional add-fused cadence at 8,000 bytes for the FB-3090 tagged-last-line hybrid variant, versus **12.36 µs** for the GTT add-fused variant. The one-way visible result for the hybrid variant is 2.95 µs. Run-A was invalidated by a mono-compile harness bug and is excluded; run-B is the archived result used here. The hybrid FB/tagged path must not be described as pure VRAM↔VRAM.

## Matched P2PBAR GTT/direct curve

The 2026-12-29 baseline is the most direct like-for-like comparison in the public package. Campaign `092721` is GTT; campaign `092758` is Direct WA1. Both runs use the `mixed` series with `N=64`, `n_eval=64`, `viol=0`, `badp_total=0`, and `mix_sum` complete.

| Payload | GTT `rt_ack` median | Direct `rt_ack` median | GTT cadence | Direct cadence |
|---:|---:|---:|---:|---:|
| 2,640 B | 38.912 µs | **15.360 µs** | 672.768 µs | 144.384 µs |
| 5,120 B | 40.960 µs | **17.408 µs** | 1,290.240 µs | 275.456 µs |
| 20,480 B | 46.080 µs | **22.528 µs** | 5,024.768 µs | 1,035.264 µs |

`rt_ack` is NVIDIA source VRAM ready → ACK1 on the NVIDIA clock. Cadence includes ACK2, full validation, and refill; it is not a pure communication latency. The derived slope is identical in the two modes (2.488839 GB/s decimal), but it is not a pure PCIe bandwidth measurement because the metric includes protocol work.

Evidence:

- [`results/curve_092721_092758/ANALYSIS.json`](../results/curve_092721_092758/ANALYSIS.json)
- Six sanitized JSON files in [`results/curve_092721_092758/`](../results/curve_092721_092758/)
- [`results/curve_092721_092758/analyze_baseline.py`](../results/curve_092721_092758/analyze_baseline.py)

The direct JSON explicitly records `wa_is_gtt=false`, W_A/W_D `placement=VRAM_rBAR`, `sgtHasPages=0`, and `aperture_ok=true`. These are archived sanitized summaries, not per-turn raw samples.

## Directional GTT/direct context

Z1's archived target comparison reports:

| Target | SM write | SM read |
|---|---:|---:|
| GTT host RAM | 6.05 GB/s | 13.2 GB/s |
| AMD VRAM rBAR | **13.02 GB/s** | 3.54 GB/s |

This is directional archived evidence, not a matched root A/B. It supports a push-first design and cautions against remote reads in a latency-critical path.

The standalone GTT CE result in [`results/historical_validated.json`](../results/historical_validated.json) is **11.26 GB/s** for system-memory→window and **6.91 GB/s** for window→system-memory at 32 MiB, with `bad=0`. It comes from a different harness and must not be compared as though it were the SM-push row.

A separate P2PDUAL run measured **5.29 µs** for an AMD→NVIDIA BAR1 door. Its GTT control arm was not in the same harness, so this document does not present a matched ratio against X51Z. The practical design implication is to choose the signaling and payload paths deliberately rather than assuming direct VRAM is faster for every metric.

## Application guidance

- **Small control messages:** use the measured push/door protocol appropriate to the memory placement; avoid host round trips in the critical path.
- **Bulk data:** use the GTT CE façade where appropriate, or the dedicated direct-path SM/CE benchmarks on an authorized target. Record which memory domain is actually used.
- **Inference adapters:** adapt engine-owned buffers to `BufInfo.devVa` and the existing `Link`/`Session` APIs. The engine must order its own kernels and verify integrity before consumption. No engine-specific plugin is included or validated.
- **Intel and other hardware:** contributions are welcome, but no Intel compatibility is claimed by the archived RTX 3090 ↔ R9700 results.

## Source register

| Experiment | Date | Evidence available in this package |
|---|---|---|
| X51X3 / Z1 | 2026-12-08 | Archived report summaries in the table above; not rerun |
| Y2 / X54 | 2026-12-08/09 | Archived report summaries; not rerun |
| X51Z | 2026-12-08 | [`benchmarks/x51z/](../benchmarks/x51z/) and archived report summary |
| R22e v3 | 2026-12-10 | [`benchmarks/r22e/](../benchmarks/r22e/) and archived report summary |
| P2PQUEEN run-B | 2026-12-11 | Archived report summary; invalid run-A excluded |
| P2PDUAL | 2026-12-11 | Archived report summary; no matched GTT control arm |
| DP2P-INT | 2026-12-08 | [`results/historical_validated.json`](../results/historical_validated.json) |
| P2PBAR 092721/092758 | 2026-12-29 | Six sanitized JSON files and derived analyzer under [`results/curve_092721_092758/`](../results/curve_092721_092758/) |

## Reproduction and boundaries

CPU-only checks and archived JSON analysis can be run with:

```sh
make test BUILD_DIR=build
python3 results/curve_092721_092758/analyze_baseline.py \
  results/curve_092721_092758
```

These commands do not access a GPU. GPU builds and runtime benchmarks require a separate authorized target and the appropriate CUDA/HIP/NVIDIA/AMD stack. Direct VRAM/rBAR and escape modes require privileges and the applicable patch; they never silently fall back to GTT or host memory.

The included `pb_run.py` is an earlier parameterized P2PBAR reference. The archived WA1 curve used a separate updated harness; its sanitized JSON is included as evidence, but this package does not claim that the older runner reproduces that exact curve.

See [Limitations](LIMITATIONS.md), [Reproduction](REPRODUCTION.md), and [Exclusions](../EXCLUSIONS.md) for the full boundaries.
