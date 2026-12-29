# DirectP2P Commercial License — Term Sheet 1.0

**Term sheet for future commercial agreements; no commercial agreement is signed by this document.**

## 1. Parties

- Licensor and rights holder: **Jonathan Boisson, an individual**, independently of JB O Concept, only to the extent of rights he owns or controls.
- Licensee: [client or organization].

## 2. Purpose and scope

This term sheet describes the proposed DirectP2P Commercial License. The commercial license covers **Commercial Production Use** as defined in the DirectP2P Community License 1.0 or its applicable version, including:

- production deployment or operational use in a commercial context, including a business’s internal production operations;
- direct, indirect, embedded, hosted, managed, or behind-the-scenes use;
- use through an inference engine, API, SDK, framework, model, or another software component, even if that integrator or the final product is free of charge; and
- sale or commercial distribution of the Software.

Free-of-charge distribution, hosting, or use of an integrator does not remove the commercial license requirement when the overall use is Commercial Production Use.

## 3. Rights granted

Subject to the signed commercial agreement, the Licensor will grant the Licensee the rights necessary for Commercial Production Use, including:

- use, modification, distribution, sale, and integration of the Software;
- sublicensing only to the extent necessary to offer the Licensee’s products or services and expressly authorized by the commercial agreement;
- patent rights necessary for those uses, only to the extent the Licensor owns or can license or sublicense them; and
- any duration, territorial scope, fees, support, and additional warranties expressly stated in the signed agreement.

No fee, revenue threshold, royalty, support commitment, or other commercial term is fixed by this term sheet. The parties may negotiate those terms case by case.

The DirectP2P Community License does not grant a right to sell copies. Any sale or commercial distribution requires the separate written commercial license.

## 4. DirectP2P core and excluded materials

The commercial license covers only the DirectP2P-authored original source code, original documentation, and original DirectP2P userspace components expressly identified as Software in `NOTICE.md` and `MANIFEST.json`, and only to the extent the Licensor holds or controls the necessary rights.

The following are excluded from the licensed Software for their own code:

- purely independent adapters whose code does not copy or modify the Software;
- the NVIDIA patch, NVIDIA upstream files, NVIDIA kernel modules, and proprietary NVIDIA materials;
- third-party components and any material for which the Licensor does not hold redistribution rights; and
- proprietary NVIDIA binaries, `libcuda`, compiled kernel modules, and other non-redistributable components.

This exclusion does not remove the commercial license requirement when the overall use of the Software is Commercial Production Use. Any copied or modified portion of the Software remains subject to the applicable DirectP2P license.

## 5. Independent adapters and third-party components

An independent adapter whose own code does not copy or modify the Software may be published under MIT or another license for that independent code. That license grants no rights in the Software and does not remove the commercial license requirement for use of the Software, including indirect or behind-the-scenes use.

The commercial license does not remove, replace, or limit the licenses or notices of third-party components. Each third-party component retains its own terms.

NVIDIA upstream files in the `open-gpu-kernel-modules` package remain under their own MIT terms, and the resulting Linux kernel module remains dual licensed MIT/GPLv2 under NVIDIA’s `COPYING`. The NVIDIA patch modifies those upstream files and is a separate component, not part of the DirectP2P core. Any distribution of the patch or a resulting module must preserve the applicable MIT/GPLv2 terms, notices, and corresponding-source obligations. This commercial term sheet grants no rights in those materials.

Original DirectP2P userspace code and documentation are distinct from NVIDIA code and remain governed by the applicable DirectP2P license only when separately identified as Software in `NOTICE.md` and `MANIFEST.json`.

## 6. General representations and warranties

The Licensor represents that he has the authority to grant the rights expressly stated in the signed commercial agreement for the Software, to the extent of the rights he owns or controls. No representation is made for excluded third-party or proprietary materials.

Except for warranties expressly stated in the signed commercial agreement or required by applicable law, the Software and third-party materials are provided “AS IS”, without warranties or conditions of any kind. The Licensee remains responsible for complying with the licenses and notices applicable to third-party components.

## 7. Breach and termination

Use outside the licensed scope without the required commercial license is a material breach and may constitute copyright infringement. The signed commercial agreement must provide for a written notice identifying the breach and invoking the termination clause. For a curable breach, a thirty (30) day cure period applies; for Commercial Production Use without the required license, immediate cessation of that use is required upon notice. Upon termination, the rights granted by the commercial license cease without affecting accrued obligations, separate written commercial licenses, or third-party license terms.

## 8. Future versions and release

The Licensor may designate future versions of the DirectP2P Community License or Commercial License in writing. Future versions apply only to distributions or agreements made after their effective date and do not retroactively alter licenses already granted.

There is no automatic conversion to another license after a date. This term sheet does not itself constitute a commercial agreement. The separate authorization to publish this source repository does not convert these terms into a commercial license.

## 9. Governing law

This term sheet and any non-contractual obligations arising out of or relating to it are governed by French law, without regard to conflict-of-laws rules, subject to mandatory intellectual-property and consumer rules. The courts of Paris, France, have jurisdiction over disputes between professionals; consumers retain the right to use their competent courts.
