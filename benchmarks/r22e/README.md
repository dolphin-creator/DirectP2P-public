# R22e J1-DIRECT

Public sources: `r22e_run.py`, `r22e_amd.cpp`, and `r22e_analyze.py`.

Historical sealed R22e v3 summary (campaign commit `41e045b`, not rerun): the J1 DIRECT VRAM-to-VRAM transport was measured on a single NVIDIA clock without clock pairing.

- Push of 8000 bytes: median `4.096 µs`; p05 `4.096 µs`; p95 `5.12 µs`.
- SEQ door (flag emitted to acknowledgement read): median `2.048 µs`, minimum `1.024 µs`.
- SEQ cadence `6.144 µs`; PIPE `5.12 µs/tour` (`1.56 GB/s` wire).
- Version-4 stores: 16 bytes × 500; reported improvement `-43%` versus the 8-byte variant.
- Reported emitter bandwidth: `1.95 GB/s`.
- The archived run completed 1,400 SEQ + 1,400 PIPE tours with zero timeouts. The push and SEQ door are different metric perimeters.

The separate J1-DIRECT kit preparation is not a new validation. The runner requires caller-supplied `DP2P_AMD_BDF` and `DP2P_WORKDIR`; direct mode requires an authorized target and privileges and never falls back to GTT or host memory.

Raw logs, physical addresses, and operational scripts are excluded. `r22e_analyze.py` omits raw address fields from its rewritten metadata; the legacy raw-log analyzer is not included.
