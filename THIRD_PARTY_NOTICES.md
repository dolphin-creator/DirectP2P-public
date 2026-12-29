# DirectP2P Third-Party Notices

**Distribution notice register for this repository.**

## 1. Scope and preservation rule

This register records the third-party material actually included in this distribution and the external references needed to build it. `MANIFEST.json` identifies the included files, and each distributed file must retain its own copyright and license notices. The NVIDIA X51 v5b patch is included separately under `nvidia/`; proprietary binaries, `libcuda`, compiled `.ko` files, unlicensed third-party code, and Radiance integration are excluded.

No DirectP2P Community License, Commercial License, ICLA, CCLA, or Existing Works Grant relicenses a third-party component or grants rights that the DirectP2P rights holder does not hold. A component without a redistributable license, and any proprietary or otherwise non-redistributable component, is excluded and is not granted.

The license texts are provided for convenience in `licenses/`. The source files’ own notices remain controlling for each copied or modified file.

The corresponding NVIDIA and KFD declaration copies in `benchmarks/p2pbar/`, `benchmarks/r22e/`, `benchmarks/x46b/`, `benchmarks/z2/`, and `benchmarks/x51z/` are covered by the same upstream notices and license texts above; the DirectP2P benchmark license does not relicense those declarations.

## 2. Register

| Component or reference | Source and version | Applicable terms and required notice | DirectP2P treatment |
|---|---|---|---|
| NVIDIA `open-gpu-kernel-modules` | `https://github.com/aikitoria/open-gpu-kernel-modules`, commit `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`; root `COPYING` | Except where noted otherwise, individual files are MIT. The root notice identifies “Copyright (c) 2021 NVIDIA CORPORATION & AFFILIATES. All rights reserved.” The resulting Linux kernel module is dual licensed MIT/GPLv2. Per-file SPDX copyright notices must also be preserved. | Upstream notices are preserved if unmodified upstream material is included. The DirectP2P licenses grant no rights in NVIDIA files or modules. |
| NVIDIA header `kernel-open/common/inc/nv-ioctl.h` | `https://github.com/aikitoria/open-gpu-kernel-modules`, commit `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`; `https://raw.githubusercontent.com/aikitoria/open-gpu-kernel-modules/c8bff5400e2fc8bda4cb9a141fb596aad607a35f/kernel-open/common/inc/nv-ioctl.h` | `SPDX-FileCopyrightText: Copyright (c) 2020-2025 NVIDIA CORPORATION & AFFILIATES. All rights reserved.` `SPDX-License-Identifier: MIT`; preserve the full MIT permission and warranty notice in the file or the accompanying NVIDIA `COPYING`. | Matching declarations are copied or modified in `src/dp2p_ce.cpp`, `benchmarks/x46b/x46b_bench.cpp`, and `benchmarks/z2/z2_e1.cpp`; the X51-specific modifications are documented separately from the upstream notice. |
| NVIDIA header `src/common/sdk/nvidia/inc/nvos.h` | `https://github.com/aikitoria/open-gpu-kernel-modules`, commit `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`; `https://raw.githubusercontent.com/aikitoria/open-gpu-kernel-modules/c8bff5400e2fc8bda4cb9a141fb596aad607a35f/src/common/sdk/nvidia/inc/nvos.h` | `SPDX-FileCopyrightText: Copyright (c) 1993-2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.` `SPDX-License-Identifier: MIT`; preserve the full MIT permission and warranty notice in the file or the accompanying NVIDIA `COPYING`. | Matching declarations are copied or modified in `src/dp2p_ce.cpp`, `benchmarks/x46b/x46b_bench.cpp`, and `benchmarks/z2/z2_e1.cpp`; the X51-specific modifications are documented separately from the upstream notice. |
| NVIDIA patch associated with DirectP2P experiments, X51 v5b | Public patch SHA-256 `994412b56361fb390a798b720b7cc105a5d027651e97b98f7345d24d50c9837a`; original canonical SHA-256 before comment-only confidentiality sanitization `76c75916963c14c13cb131602456323bf090d51c6af6e974ca2bbb0555960e55`; modifications to 10 upstream files | It modifies NVIDIA upstream files and remains subject to the applicable MIT/GPLv2 terms and notices. A distributed resulting module may require corresponding-source compliance under GPLv2. | Included separately as `nvidia/patch/x51-import-kernel-v5b-public.patch`, with provenance and notices. Only comments containing deployment or hardware identifiers were generalized; code and SPDX notices are preserved. It is separate from the DirectP2P core and is not relicensed by DirectP2P licenses. |
| Linux UAPI `include/uapi/linux/kfd_ioctl.h` | `https://github.com/torvalds/linux`, tag `v6.1`; `https://raw.githubusercontent.com/torvalds/linux/v6.1/include/uapi/linux/kfd_ioctl.h` | Header notice: “Copyright 2014 Advanced Micro Devices, Inc.” with the MIT permission and warranty notice reproduced in Section 4. | Matching declarations are included in `src/pingpong_amd_z.cpp`, `benchmarks/p2pbar/pb_amd.cpp`, `benchmarks/r22e/r22e_amd.cpp`, `benchmarks/x46b/x46b_bench.cpp`, `benchmarks/z2/z2_e1.cpp`, and `benchmarks/x51z/pingpong_amd_z.cpp`; preserve the exact source, version, and header notice. |
| Linux UAPI `include/uapi/drm/drm.h` | `https://github.com/torvalds/linux`, tag `v6.1`; `https://raw.githubusercontent.com/torvalds/linux/v6.1/include/uapi/drm/drm.h` | Header notice: “Copyright 1999 Precision Insight, Inc., Cedar Park, Texas.” and “Copyright 2000 VA Linux Systems, Inc., Sunnyvale, California. All rights reserved.” with the MIT permission and warranty notice reproduced in Section 4. | Matching declarations are included in `src/dp2p_link.cpp`; preserve the exact source, version, and header notice. |
| AMD ROCm/HIP runtime and headers | Target system installation; vendor distribution | Vendor terms and notices apply. | Not bundled. Required to build the HIP partners; obtain and preserve the target vendor notices separately. |
| NVIDIA CUDA runtime and driver interfaces | Target system installation; vendor distribution | Vendor terms and notices apply. | Not bundled. Required for GPU targets; proprietary `libcuda`, firmware, and binaries are excluded. |
| NVIDIA `gdrcopy` | `https://github.com/NVIDIA/gdrcopy`; `LICENSE` | “Copyright (c) 2014-2021, NVIDIA CORPORATION. All rights reserved.” under the MIT terms reproduced in Section 4. | Bibliographic reference only; no source is included or granted by this notice. Any later inclusion requires preservation of this notice and the MIT terms. |
| `noon-at-cgn/geforce-bar1-resize` | `https://github.com/noon-at-cgn/geforce-bar1-resize`; `LICENSE` | “MIT License Copyright (c) 2026 noon-at-cgn” under the MIT terms reproduced in Section 4. | Bibliographic reference only; no source is included or granted by this notice. Any later inclusion requires preservation of this notice and the MIT terms. |
| `Cinderella-Man/vramshare` | `https://github.com/Cinderella-Man/vramshare` | No license identified in the supplied audit. | Bibliographic reference only. No code, patch, or text is reused, included, or granted. Excluded. |
| `mcornea/geforce-gpudirect-rdma` | `https://github.com/mcornea/geforce-gpudirect-rdma` | No license identified in the supplied audit. | Bibliographic reference only. No code, patch, or text is reused, included, or granted. Excluded. |
| Proprietary NVIDIA binaries, `libcuda`, `.ko` files, compiled kernel modules, and other non-redistributable components | No redistributable license granted by DirectP2P | Their own terms apply; no DirectP2P rights are granted. | Excluded. No inclusion or grant is made. |
| Third-party material without a redistributable license or material for which no redistribution rights are held | No confirmed redistributable license or rights holder permission | No rights are granted by this notice or by the Existing Works Grant beyond rights actually held by the relevant rights holder. | Excluded. Original DirectP2P copies and ports are covered only by the Existing Works Grant to the extent Jonathan Boisson holds or controls the necessary rights. |

## 3. NVIDIA license text

The exact root `COPYING` for NVIDIA `open-gpu-kernel-modules` tag `615.71.09` is preserved as `licenses/NVIDIA-COPYING-615.71.09.txt`. It contains the MIT notice and the GPLv2 text. The canonical GPLv2 text is also provided as `licenses/GPL-2.0-only.txt`, retrieved from `https://raw.githubusercontent.com/torvalds/linux/v6.1/LICENSES/preferred/GPL-2.0`.

For any NVIDIA header copied into another file, retain that header’s own SPDX copyright and license lines in addition to the root notices. Do not replace per-file years or holders with the root `COPYING` notice.

## 4. MIT notices to preserve

The following notices are reproduced from the identified upstream sources. They are notice texts, not a grant of rights in any excluded component.

### NVIDIA `gdrcopy` — MIT

Copyright (c) 2014-2021, NVIDIA CORPORATION. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### `noon-at-cgn/geforce-bar1-resize` — MIT

MIT License

Copyright (c) 2026 noon-at-cgn

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### Linux KFD UAPI — MIT notice

Copyright 2014 Advanced Micro Devices, Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### Linux DRM UAPI — MIT notice

Copyright 1999 Precision Insight, Inc., Cedar Park, Texas.
Copyright 2000 VA Linux Systems, Inc., Sunnyvale, California.
All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next paragraph) shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL VA LINUX SYSTEMS AND/OR ITS SUPPLIERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## 5. Distribution rule

The final file list is reconciled with this register in `MANIFEST.json`. Preserve all per-file notices, include the applicable license texts, and exclude any component whose redistribution is not authorized. This register is part of the distribution and does not replace the notices in the distributed files.
