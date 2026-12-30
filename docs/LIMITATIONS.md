# Limitations and excluded paths

## Explicitly unvalidated

- GPU compilation and execution of the copied C++/HIP sources.
- Direct-VRAM/rBAR and mixed GTT-door/VRAM-payload placements beyond the archived evidence.
- `--escape`/privileged mode and root helper workflows.
- Push-push (`--pp`) and producer/consumer variants on the public candidate.
- Multi-channel/coexistence, long-run stability, and real multi-GPU device selection.
- Keeper behavior with the real CUDA runtime; the CPU tests use a fake runtime.
- HIP builds, Radiance integration, and stock-driver generalization.

The high-level `Link` façade is intentionally GTT-only. `importMode=0` is rejected explicitly instead of silently substituting a GTT allocation for a Direct VRAM/rBAR request. Dedicated benchmark sources are separate from that façade.

## CPU-tested corrections

The public candidate includes idempotent `Link`/`Session` cleanup, early-return descriptor cleanup, keeper double-start protection, startup error propagation, an explicit CUDA ordinal, and XCARD selection by `/dev/nvidiaN`/`minor_number` in the mock. These checks do not certify a hardware path.

## Evidence limitations

Only the clock64 campaign contains raw per-turn samples suitable for independent latency reconstruction. Other archived campaigns, including the matched P2PBAR curve, are preserved as sanitized summaries and are marked indicative where appropriate. Historical benchmark summaries in `benchmarks/` are not new GPU runs. No current GPU state was inspected. The [performance evidence guide](PERFORMANCE.md) records the measurement perimeters for the README figures.

## Exclusions

The package excludes root scripts, compiled NVIDIA kernel modules, proprietary or non-redistributable binaries, legacy duplicate prototypes, raw run logs, device snapshots, physical/DMA address fields, credentials, and deployment-specific operational identifiers. The untracked `p2pbar_v2` prototype, incomplete X51V runner material, and raw-BAR/E3 helpers are not included as validated sources.

A comment-sanitized public form of the NVIDIA X51 v5b source patch is included separately under `nvidia/`; see `EXCLUSIONS.md` and `MANIFEST.json` for the final boundaries.

`src/dp2p_ce*` and the mock use the protocol field name `sgtDma0` as part of the existing ioctl ABI. That source identifier is not a retained device address; sensitive address values were removed from JSON copies. No private absolute paths or deployment PCI identifiers are intentionally included.
