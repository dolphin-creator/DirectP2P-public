# X46b ACK measurements

Public source: `x46b_bench.cpp`. Set `DP2P_AMD_BDF`, `DP2P_AMD_RENDER_MINOR`, and optionally `DP2P_NV_DEVICE_INDEX` before running it.

Historical sealed ACK summaries, not rerun:

- ACK1, 220-byte payload: `n=64`, median `2.290 µs`, p05 `2.273 µs`, p95 `2.624 µs`.
- ACK2, 240-byte payload: `n=32`, median `2.258 µs`, p05 `2.232 µs`, p95 `2.530 µs`.
- Payload size for both measurements: 64 bytes.

The earlier bandwidth ceiling is superseded by the Z2 result: CPU reading of NVIDIA VRAM was measured at `3.542 GB/s` (median, `n=1`). No new GPU measurement was performed while packaging these sources.
