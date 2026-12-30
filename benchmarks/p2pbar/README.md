# P2PBAR

Public sources: `pb_run.py`, `pb_amd.cpp`, `p2pbar_geom.py`, and `pb_analyze.py`.

## Earlier archived summaries

These historical sealed summaries were not rerun during packaging:

- CHAIN: `n=128`, `rc=0`, `stn=3`, echo median `3072 ns`.
- Earlier MIXED final: `n=128`, `rc=0`, `stn=3`, `viol=0`, `badp_total=0`, `rt_ack` median `40.96 µs`.
- PIPE: `n=256`, cadence median `6.144 µs`.
- An older direct-mixed smoke returned `rc=7`; it is not the later paired WA1 curve below.

## Matched 2026-12-29 curve

The public sanitized evidence contains the later paired GTT/Direct WA1 runs `092721` and `092758`:

- `rt_ack` median at 2,640 / 5,120 / 20,480 bytes: GTT `38.912 / 40.960 / 46.080 µs`; Direct `15.360 / 17.408 / 22.528 µs`.
- Both modes use `mixed`, `N=64`, `n_eval=64`, `viol=0`, and `badp_total=0`.
- The direct JSON records `wa_is_gtt=false` and W_A/W_D `placement=VRAM_rBAR`.
- See [`../../results/curve_092721_092758/`](../../results/curve_092721_092758/) for the six JSON files and analyzer, and [`../../docs/PERFORMANCE.md`](../../docs/PERFORMANCE.md) for measurement boundaries.

`PB_MODE=gtt` is the unprivileged GTT path. `PB_MODE=direct` is a separate Direct VRAM/rBAR path requiring an authorized target, privileges, and the applicable X51 patch. It has no silent GTT or host-memory fallback. Set `DP2P_AMD_BDF`, `DP2P_WORKDIR`, and optionally `DP2P_TINYGRAD_PATH` before running the runner.

The included `pb_run.py` is an earlier parameterized reference. The archived WA1 curve used a separate updated harness; its sanitized JSON is included as evidence, but this package does not claim that the older runner reproduces that exact curve.

Raw logs and address-bearing result files are excluded. See `../PROVENANCE.json` for source provenance.
