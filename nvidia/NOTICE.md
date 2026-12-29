# NVIDIA third-party notices

## Upstream source and license

The included public patch is a comment-sanitized form of the canonical X51 v5b patch and applies to the upstream source identified in `PROVENANCE.json`:

- Repository: `https://github.com/aikitoria/open-gpu-kernel-modules`
- Branch: `615.71.09-p2p`
- Commit: `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`

Only comments containing deployment or hardware identifiers were generalized in the public patch. Code, SPDX notices, and diff structure are preserved; the original private patch is not included. See `PROVENANCE.json` for both hashes and the exact sanitization scope.

The upstream root `COPYING` file is included verbatim as `licenses/NVIDIA-COPYING`. Except where noted otherwise, individual files are licensed under the MIT license with the NVIDIA copyright notice; when linked together to form a Linux kernel module, the resulting module is dual licensed as MIT/GPLv2 under that notice. The same file contains the complete GNU General Public License version 2 text.

The modified upstream source files retain their own SPDX copyright and license headers. The exact headers extracted from the upstream commit for the files touched by the patch are recorded in `licenses/SPDX_INVENTORY.json`.

## Notice introduced by the patch

The patch adds `kernel-open/nvidia/nv-dmabuf-import.c` with these exact notices:

```text
SPDX-FileCopyrightText: Copyright (c) 2026 JB O Concept
SPDX-License-Identifier: MIT OR GPL-2.0
```

This notice is preserved exactly as it appears in the canonical patch. It is not an assertion of NVIDIA copyright over the new file. The historical JB O Concept notice is likewise not a new ownership assertion; rights in the patch are limited to those actually held by Jonathan Boisson. No attempt is made to relicense NVIDIA upstream code or to remove third-party notices.

## Scope of this package

This directory contains source patch text, reference metadata, and license notices only. It does not contain a proprietary NVIDIA binary, `libcuda`, a compiled `nvidia.ko`, or DirectP2P core source code. DirectP2P and third-party components retain their respective terms; this notice does not grant rights to proprietary NVIDIA material.
