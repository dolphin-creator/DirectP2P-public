# DirectP2P NOTICE

Copyright (c) 2026 Jonathan Boisson. All rights are reserved except as expressly granted by the applicable DirectP2P license.

The DirectP2P Community License 1.0 and/or a separate written DirectP2P Commercial License applies only to the DirectP2P-authored original source code, original documentation, curated benchmark sources, and original DirectP2P userspace components whose `rights_scope.category` in `MANIFEST.json` is `directp2p_core`, `directp2p_documentation`, or `public_benchmark`, and only to the extent the rights holder holds or controls the necessary rights. For mixed files, `rights_scope.third_party_components` and `rights_scope.notice_ref` identify the third-party material and the notices that remain applicable; inclusion in the distribution does not grant rights in those materials.

The DirectP2P core is separate from the NVIDIA patch, NVIDIA upstream files, NVIDIA kernel modules, third-party components, purely independent adapters for their own code, proprietary NVIDIA binaries, `libcuda`, compiled kernel modules, and other non-redistributable materials. No rights in those excluded materials are granted by the DirectP2P licenses.

The curated files under `benchmarks/` contain DirectP2P-authored experimental source and, where identified in `THIRD_PARTY_NOTICES.md` and `MANIFEST.json`, copied or modified third-party declarations. Only the DirectP2P-authored portions are covered by the DirectP2P licenses; third-party portions retain their own licenses and notices. Their historical result summaries are evidence labels, not new GPU certifications. No third-party benchmark framework, proprietary driver binary, or closed experimental result log is included by this notice.

A comment-sanitized public form of the canonical NVIDIA X51 v5b patch is included separately under `nvidia/` for review and reproduction. Only comments containing deployment or hardware identifiers were generalized; code, SPDX notices, and diff structure are preserved. The original private patch is not included. The public patch and original canonical hashes, upstream provenance, and verification status are recorded in `nvidia/PROVENANCE.json`. The patch is not part of the DirectP2P core and is not relicensed by the DirectP2P Community License or Commercial License. Its upstream NVIDIA files and the patch remain subject to their applicable MIT/GPLv2 terms and notices. No proprietary NVIDIA binary, `libcuda`, compiled `.ko`, or other non-redistributable component is included.

The patch added file `kernel-open/nvidia/nv-dmabuf-import.c` carries the original notice `SPDX-FileCopyrightText: Copyright (c) 2026 JB O Concept` and `SPDX-License-Identifier: MIT OR GPL-2.0`. That notice is preserved exactly in the patch; this root notice does not assert or transfer ownership of the contribution.

NVIDIA upstream files in `open-gpu-kernel-modules` remain under their own MIT terms, and the resulting Linux kernel module remains dual licensed MIT/GPLv2 under NVIDIA’s `COPYING`. The applicable texts and notices are provided in `licenses/`, `nvidia/licenses/`, and `THIRD_PARTY_NOTICES.md`.

The Software is provided “AS IS”, without warranty of any kind, to the maximum extent permitted by applicable law. Nothing in this notice limits liability that cannot lawfully be excluded or limited.
