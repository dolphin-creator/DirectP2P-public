# Benchmark sources

These directories contain the public, parameterized forms of the experimental benchmark sources used by DirectP2P. They are source references, not a claim of a new GPU run. Hardware results are historical and were not rerun while preparing this package. The [performance evidence guide](../docs/PERFORMANCE.md) explains which numbers are matched and which measurement perimeters differ.

## Caller-supplied configuration

Set the deployment values explicitly; no private device identifier or operational path is baked into these files:

- `DP2P_AMD_BDF`: AMD PCI BDF for the partner/render device.
- `DP2P_AMD_RENDER_MINOR`: AMD DRM render minor used by KFD partner programs that require an explicit render minor; other partners can derive it from the AMD BDF.
- `DP2P_NV_BDF`: NVIDIA PCI BDF for link observations or CUDA device selection.
- `DP2P_NV_DEVICE_INDEX`: NVIDIA device index used by the C++ benchmark helpers; defaults to `0` when unset.
- `DP2P_WORKDIR`: directory for generated logs and result files; defaults to the current directory.
- `DP2P_TINYGRAD_PATH`: optional tinygrad checkout to add to `PYTHONPATH`.
- `DP2P_HEALTH_URL`: optional health endpoint. It is disabled when unset; no production integration is required.
- `NVCC`: NVIDIA compiler command; defaults to `nvcc`.

Direct VRAM/rBAR and escape-based modes require an authorized target, the appropriate privileges, and the separately documented NVIDIA patch where applicable. They do not fall back to GTT or host memory. Do not run root helper scripts or modify a loaded driver as part of a source review.

## Source map

- `p2pbar/`: P2PBAR GTT/direct runner, AMD partner, geometry helper, and analyzer. The direct mode is a separate privileged path.
- `r22e/`: R22e J1-DIRECT runner, AMD partner, and analyzer. The historical sealed transport result is documented in `README.md`.
- `x51v/`: aperture-check helper from the X51V tag. The complete historical runner is not present in the exported Git tag and is not represented as complete here.
- `x46b/`: X46b source for the historical ACK1/ACK2 measurements.
- `z2/`: Z2 CE source and the E1 direct-BAR measurement source. CE and raw-BAR experiments are not claimed as validated by the CPU tests.
- `x51z/`: push-pull calibration runner and AMD/NVIDIA partner sources.

## Reproduction and evidence limits

Python sources were syntax-checked during packaging. C++/CUDA/HIP hardware programs were not built or run in this environment; HIP headers are unavailable. Historical metrics are summarized in each directory's `README.md` and are labelled `validated_historical_not_rerun` where the source evidence supports that label.

Raw logs, physical/DMA addresses, operational scripts, and manifests with invalid entries are intentionally excluded. See `../EXCLUSIONS.md` and `../docs/LIMITATIONS.md`.
