# Limitations and excluded paths

## Explicitly unvalidated

- GPU compilation and execution of the copied C++/HIP sources.
- Direct-VRAM/rBAR and mixed GTT-door/VRAM-payload placements beyond the archived evidence.
- `--escape`/privileged mode and root helper workflows.
- Push-push (`--pp`) and producer/consumer variants.
- Link keeper, multi-channel/coexistence, and long-run stability.
- Radiance integration and stock-driver generalization.

## Evidence limitations

Only the clock64 campaign contains raw per-turn samples suitable for independent latency reconstruction. Other archived campaigns are preserved as sanitized summaries and are marked indicative. The warm campaign lacks complete restoration evidence; the baseline GTT campaign records a failed restoration state. No current GPU state was inspected.

## Exclusions

The package excludes root scripts, compiled NVIDIA kernel modules, proprietary or non-redistributable binaries, legacy duplicate prototypes, run logs, device snapshots, and raw address/operational fields. A comment-sanitized public form of the NVIDIA X51 v5b source patch is included separately under `nvidia/`; see `EXCLUSIONS.md` and `MANIFEST.json` for the final boundaries.

`src/dp2p_ce*` and the mock use the protocol field name `sgtDma0` as part of the existing ioctl ABI. That source identifier is not a retained device address; sensitive address values were removed from JSON copies. No private absolute paths or deployment PCI identifiers are intentionally included.
