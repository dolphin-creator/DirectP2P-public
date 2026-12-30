# Archived evidence

This directory contains 25 sanitized JSON files copied from existing validated/indicative campaign artifacts. No run logs or device snapshots are included.

| Campaign | Files | Evidence status |
|---|---:|---|
| `clock_ab_112748` | 4 | Raw per-turn samples; independently reanalyzable |
| `opt_ab_101459` | 14 | Sanitized summaries; indicative where raw samples are absent |
| `curve_092721_092758` | 6 | Sanitized summaries; indicative where raw samples are absent |
| `p2pbar_curve_warm_4_wa1_105945` | 1 | Sanitized summary; indicative and incomplete restoration evidence |

`historical_validated.json` is a separate summary of historical hardware reports. It is not a new measurement and does not make those reports current GPU validation.

Sanitization removes device virtual/DMA addresses, absolute paths, timestamps, operational after-state fields, and credential-like keys. Final file hashes are in `manifest.json`; the manifest records source provenance separately from the sanitized output hash.

Reproduce CPU analysis with the commands in `docs/REPRODUCTION.md`. Do not interpret a summary-only campaign as independently recomputed per-turn latency evidence. The [performance evidence guide](../docs/PERFORMANCE.md) collects the README's hardware numbers and their source perimeters.
