# X51V Direct VRAM helpers

The included `check_aperture.py` is a parameterized read-only helper from tag `rd-2026-12-08-x51v-directvram` (commit `3f41c8b86a9ae1057885c095351a347cea3cdad2`). It accepts a PCI BDF and DMA address from the caller and only inspects `lspci` output.

Historical tag summaries, not rerun:

- `REGULAR_OK`: 8-byte / 64 MiB / 8 MiB case.
- `REGULAR_FAILED`: 1 MiB case.
- `PP_PUSH_PULL_OK`: 4-byte / 64 MiB, RTT `3.456 µs`.
- `PP_PULL_PUSH_OK`: 4-byte / 64 MiB, RTT `5.120 µs`.
- `ESCAPE_DRY_RUN_OK`: dry run only, not proof of a real escape or aperture mapping.
- `REGULAR_STEP4_FAILED`: 1 MiB; `REGULAR_STEP5_FAILED`: 32 MiB.

The complete historical runner is not present in the exported Git tag and is not represented as complete in this package. No real aperture mapping or Direct VRAM path is certified by this helper.
