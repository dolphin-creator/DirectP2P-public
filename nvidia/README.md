# DirectP2P NVIDIA X51 v5b patch

## Scope

This directory contains the canonical NVIDIA X51 v5b patch and its provenance, separate from the DirectP2P userspace core. It does not contain a proprietary NVIDIA binary, `libcuda`, a compiled `nvidia.ko`, or a probe binary.

The patch is distributed with the upstream NVIDIA notices and the applicable MIT/GPLv2 terms. The DirectP2P Community License and Commercial License do not relicense NVIDIA upstream files or the patch.

## Exact reference

- Patch: `patch/x51-import-kernel-v5b-public.patch`
- Public patch SHA-256: `994412b56361fb390a798b720b7cc105a5d027651e97b98f7345d24d50c9837a` (47,993 bytes; 1,128 lines; 10 diff files).
- Original canonical patch SHA-256 before comment-only confidentiality sanitization: `76c75916963c14c13cb131602456323bf090d51c6af6e974ca2bbb0555960e55`. The original private patch is not included.
- Upstream repository: `https://github.com/aikitoria/open-gpu-kernel-modules`
- Upstream branch: `615.71.09-p2p`
- Upstream commit: `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`
- Reference tag in the original DirectP2P work: `p2p-v1.0`
- Expected srcversions reference: `reference/expected_srcversions_x51.txt`

The patch modifies 10 upstream files. Its added file, `kernel-open/nvidia/nv-dmabuf-import.c`, carries the original notice `SPDX-FileCopyrightText: Copyright (c) 2026 JB O Concept` and `SPDX-License-Identifier: MIT OR GPL-2.0`; that notice is preserved rather than rewritten.

## Verify the patch

Clone the exact upstream commit and check applicability without modifying it:

```sh
git clone https://github.com/aikitoria/open-gpu-kernel-modules.git nvidia-x51
git -C nvidia-x51 checkout c8bff5400e2fc8bda4cb9a141fb596aad607a35f
git -C nvidia-x51 apply --check /path/to/this/repository/nvidia/patch/x51-import-kernel-v5b-public.patch
sha256sum nvidia/patch/x51-import-kernel-v5b-public.patch
```

The public patch hash and a successful `git apply --check` against the clean upstream commit were verified after comment-only confidentiality sanitization. This is an applicability check only, not a build or runtime test.

## Build reference — not executed

The historical build requires the exact upstream source and the exact target kernel headers. The target reference is `7.0.0-44-generic`; a module built for another kernel is a different artifact and must not be substituted.

The historical sequence is recorded for review only:

```sh
# Do not run until the exact source, headers, gate artifacts, and maintenance window are approved.
git -C nvidia-x51 apply /path/to/this/repository/nvidia/patch/x51-import-kernel-v5b-public.patch
cd nvidia-x51/kernel-open
make -j4 nice -19
```

The final historical gate files `gate_build_x51.sh`, `GATE_OK`, and `BUILD_MANIFEST_x51.txt` are not included because they were not recovered as valid artifacts. No build success is claimed. After a future authorized build, inspect the module without loading it:

```sh
modinfo -F version nvidia.ko
modinfo -F vermagic nvidia.ko
modinfo -F srcversion nvidia.ko
sha256sum nvidia.ko
```

## Installation reference — not executed

No ready-to-run installation script is included. A future authorized procedure must verify the patch, the newly built module, the expected srcversions, and a freshly generated manifest before changing the driver. It must also record the current service/module state and create a SHA-verified backup of the original module.

The reference sequence is:

1. Confirm the exact running kernel and the expected baseline module metadata.
2. Verify the patch, new module, reference metadata, and manifest.
3. Record service state and back up the original module.
4. Stop dependent services and unload modules only after confirming that no CUDA contexts or device holders remain.
5. Replace only the intended module, run the appropriate `depmod`, and reload only the modules that were previously loaded.
6. Verify the loaded module and restore the previous service state. Never reboot automatically.

These steps are a procedure template, not a validated script. A corrected, hash-sealed kit and an explicit maintenance authorization are required before execution.

## Restoration reference — not executed

A future rollback procedure must stop dependent services, confirm that the patched module is no longer loaded, verify the SHA-verified baseline backup, restore the original module, and verify the baseline metadata. If no usable backup exists, stop and use a manual recovery plan rather than inventing a fallback value.

The historical fallback srcversion is inconsistent with the reported final value and must not be reused. Any cold restoration or reboot remains a separate manual decision.

## Tested and untested items

See `TEST_MATRIX.md` for the exact status of each item. Compilation, installation, module loading, restoration, and functional P2P verification were not run during this packaging pass. The target module and the original remote expected-srcversions file were not available locally; the included reference copy is hash-verified but is not represented as an independent remote verification.

## Licenses and notices

See `NOTICE.md`, `licenses/NVIDIA-COPYING`, `licenses/SPDX_INVENTORY.json`, and the root `THIRD_PARTY_NOTICES.md`. The upstream `COPYING` text and per-file notices are preserved. No proprietary NVIDIA material is relicensed or included.

See `VERIFICATION.md` for the checks actually performed and `BLOCKERS.md` for the remaining technical alternatives.
