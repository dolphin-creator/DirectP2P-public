# Z2 CE and direct-BAR sources

Public sources: `z2_ce.py` and `z2_e1.cpp`.

Historical Z2/E1 summary, not rerun:

- E1 direct BAR, read-only 64 MiB: median `3.542 GB/s` (`n=1`).
- E1 write: `0.967 GB/s`.
- CPU-to-RAM reference: `12.165 GB/s`.

The direct BAR reading is a measurement tool, not a new validation of the public candidate. These E1 read/write results use a different harness and link state from the Y2/X54 sustained posted-write results; do not compare them as a matched A/B. See `../../docs/PERFORMANCE.md` for the directional evidence map.

E2/CE remains unimplemented or without a sealed result; `z2_ce.py` is included as an experimental source reference, not as proof of a working CE path. Raw-BAR and E3 operational helpers are excluded from this public package.

Set `DP2P_AMD_BDF` and `DP2P_WORKDIR` for the Python source. The C++ helper requires `DP2P_AMD_BDF`, `DP2P_AMD_RENDER_MINOR`, and optionally `DP2P_NV_DEVICE_INDEX`. Direct/escape modes require an authorized target and privileges.
