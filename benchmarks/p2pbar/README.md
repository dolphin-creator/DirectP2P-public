# P2PBAR

Public sources: `pb_run.py`, `pb_amd.cpp`, `p2pbar_geom.py`, and `pb_analyze.py`.

Historical sealed summaries, not rerun during packaging:

- CHAIN: `n=128`, `rc=0`, `stn=3`, echo median `3072 ns`.
- MIXED final: `n=128`, `rc=0`, `stn=3`, `viol=0`, `badp_total=0`, `rt_ack` median `40.96 µs`.
- PIPE: `n=256`, cadence median `6.144 µs`.
- The `direct-mixed` smoke returned `rc=7`; it is not presented as a validated direct path.

`PB_MODE=gtt` is the unprivileged GTT path. `PB_MODE=direct` is a separate Direct VRAM/rBAR path requiring an authorized target, privileges, and the applicable X51 patch. It has no silent GTT or host-memory fallback. Set `DP2P_AMD_BDF`, `DP2P_WORKDIR`, and optionally `DP2P_TINYGRAD_PATH` before running the runner.

Raw logs and address-bearing result files are excluded. See `../PROVENANCE.json` for source provenance.
