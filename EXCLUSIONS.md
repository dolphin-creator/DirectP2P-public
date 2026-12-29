# Exclusions and distribution boundaries

This repository intentionally excludes:

- the private DirectP2P Git history, worktree links, and private repository metadata;
- the original private NVIDIA patch; only the documented comment-sanitized public patch is included;
- root helper scripts, privileged installation scripts, and automatic reboot or driver-change procedures;
- proprietary NVIDIA binaries, `libcuda`, compiled `.ko` files, firmware, and other non-redistributable binaries;
- Radiance integration and its closed or contradictory licensing context;
- run logs, device snapshots, raw virtual/physical/DMA addresses, credentials, and deployment-specific operational identifiers;
- third-party source or code without a redistributable license and verifiable notices;
- legacy duplicate prototypes and raw-log analyzers tied to operational session names or superseded measurements;
- the untracked `p2pbar_v2` prototype, incomplete X51V runner material, raw-BAR/E3 helpers, and other experimental sources without sealed provenance or a validated public path.

The public `benchmarks/` directory contains only the curated, parameterized sources listed in `MANIFEST.json`, plus concise historical summaries and provenance. It does not contain operational logs or root helpers.

The NVIDIA X51 v5b source patch is included separately under `nvidia/` with its upstream provenance and license notices. It is not a compiled kernel module and is not covered by the DirectP2P core license.

The final included file set and SHA-256 hashes are recorded in `MANIFEST.json`.
