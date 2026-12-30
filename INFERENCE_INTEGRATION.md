# Integrating DirectP2P with inference engines

> **Status:** design guide only. The repository contains no inference-engine plugin and no engine-specific integration has been validated. This document does not assert compatibility with a particular inference engine, GPU architecture, Intel platform, or stock driver.

## Integration boundary

DirectP2P transports buffers and synchronization. It does not implement inference scheduling, tensor or KV-cache allocation, engine stream management, or an engine plugin lifecycle.

The core C++ surface relevant to an engine adapter is defined in `src/dp2p_ce.hpp` and `src/dp2p_link.hpp`:

| Type | Methods and roles |
|---|---|
| `dp2p::Session` | `init`, `importWindow`, `allocBuf`, `copyAsync`, `wait`, `waitAll`, and `close`; lower-level NVIDIA-initiated copy-engine path |
| `dp2p::Link` | `init`, `allocBuf`, `bulkCe`, `bulkSubmit`, `ceWait`, `send`, `wait`, and `close`; high-level GTT façade and C2 example |
| `dp2p::InitParams`, `dp2p::LinkParams`, `dp2p::BufInfo`, `dp2p::CopyReq`, and `dp2p::Status` | configuration, buffer descriptions, copy requests, and error reporting |

There is no engine-agnostic tensor, cache, or buffer-registration API in this repository. An integration must adapt the engine allocator and memory management to these primitives; it must not assume an API that is not present.

## Choosing a memory path

| Path | Required behavior | Limit |
|---|---|---|
| GTT | Use `Link` or `Session` with `importMode=1` and a DMA-buf-backed AMD allocation | the GTT import path skips the aperture check; success does not prove Direct VRAM/rBAR placement |
| Direct VRAM/rBAR | use the dedicated benchmark sources and an authorized privileged setup | the high-level `Link` façade rejects other import modes; there is no silent GTT or host-memory fallback |
| System-memory staging | use `BufKind::Sysmem` for local source or destination buffers | staging is part of the measured path and must be reported |

The lower-level `Session` and high-level `Link` are not interchangeable. In particular, `Link` creates the GTT window itself, while `Session` exposes `importWindow` for a caller-supplied DMA-buf descriptor.

## Adapter responsibilities

- Allocate an engine-owned buffer with a known size, alignment, and memory domain, and export or otherwise provide its DMA-buf descriptor. The repository does not define how a particular engine allocator must do this.
- Obtain the device virtual addresses needed by each side. `BufInfo.devVa` is the address used by copy requests; `BufInfo.host` may be null for an imported window or for VRAM without a host view. Never substitute a host pointer for a device VA.
- Populate `LinkParams` or `InitParams` deliberately. `Link` reads the AMD render path and BDF from the environment when its fields are unset; device identity fields should not be inferred from one another.
- Check every returned `Status` and inspect `channels()` after initialization. A requested channel count is not proof that the requested channels were created.
- For bulk data, use `copyAsync` with `wait` or `waitAll`, or use `Link::bulkCe` for synchronous chunked copies. Use `bulkSubmit` with `ceWait` for asynchronous submission. `bulkSubmit` accepts a single request no larger than 32 MiB; `bulkCe` splits at `bulkChunk`, whose default is 32 MiB.
- Treat a CE semaphore wait as transport completion only. The engine must order its own kernels and streams and must verify data integrity before consuming the result.
- Do not use `send` and `wait` as a general tensor API. They implement the fixed C2 ping-pong payload and slot convention in the bundled partner protocol.
- Finish partner activity and call `close` before releasing engine buffers. Explicit teardown is required even though destructors also attempt cleanup.

## Device identity and configuration

| Setting | Meaning |
|---|---|
| `amdRenderPath` or `DP2P_AMD_RENDER_PATH` | AMD render node used for GEM/PRIME |
| `amdBdf` or `DP2P_AMD_BDF` | AMD PCI BDF; required by `Link` and used by partner selection |
| `nvDeviceId` or `deviceId` | NVIDIA RM instance used for `CL_DEVICE_0` |
| `devPath` | `/dev/nvidiaN`; selects the XCARD entry by device minor |
| `cudaDevice` | thread-local CUDA ordinal used only by the optional keeper |
| `DP2P_AMD_RENDER_MINOR` | required by the KFD `pingpong_amd_z` partner; not a generic engine setting |
| `DP2P_NV_BDF` | benchmark link observation or CUDA selection where supported; not a replacement for `devPath` or `nvDeviceId` |

Deployment identifiers must be supplied by the caller. Do not bake private BDFs, render minors, credentials, or operational paths into source or documentation.

## Validation and evidence checklist

- Start with `make test BUILD_DIR=build`. The mock and lifecycle tests are CPU-only and are not hardware proof.
- On an authorized target, run the integrity smoke command in `README.md` and record the actual memory path, statuses, and integrity result.
- For an engine integration, record the engine and source commit, allocator and buffer kinds, DMA-buf ownership, source and destination VAs, channel, synchronization, payload size and direction, sample count, hardware, driver and patch, and whether raw samples are available.
- Use `validated_historical_not_rerun` only for archived hardware results. Never turn an estimate into a measurement or a historical result into a current certification.
- Do not change drivers, load modules, use root, or run GPU benchmarks without separate authorization.

## Explicit non-goals

This document provides no engine-specific plugin, scheduler or stream integration, Intel compatibility, stock-driver generalization, or inference-performance claim.
