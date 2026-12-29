# NVIDIA kit limitations and alternatives

The canonical X51 v5b source patch is included. The driver deployment kit is **not validated** in this packaging pass. These are technical verification limits, not assertions that redistribution is legally prohibited.

## B1 — Target module unavailable

The target module is not present in the packaging environment and is not included. Existing artifacts report metadata for a `7.0.0-44-generic` module, but the binary and its hash were not independently recomputed here.

**Alternative:** obtain the exact module through an authorized read-only channel and recompute its SHA-256 and `modinfo` metadata before installation. Do not substitute a module built for another kernel.

## B2 — Original expected-srcversions file unavailable

The original remote reference file was not available locally. A recovered staging copy is included and its SHA-256 is verified; it is not represented as an independent verification of the original remote file.

**Alternative:** compare the original file through an authorized channel before relying on it for installation or rollback.

## B3 — Historical manifests are not seals

The existing session and tag manifests contain missing entries and mismatches. They are not used to certify this package.

**Alternative:** use `nvidia/SHA256SUMS` for the files actually included, and regenerate a deployment manifest only after the missing artifacts and corrected procedures are supplied.

## B4 — Build gate artifacts missing

The historical final `gate_build_x51.sh`, `GATE_OK`, and `BUILD_MANIFEST_x51.txt` were not recovered as valid artifacts. No compilation was run.

**Alternative:** provide the exact upstream source and target kernel headers, plus a corrected gate, in a separately authorized build and maintenance window.

## B5 — Historical procedures contain stale values

The historical installation and rollback material contains inconsistent patch, srcversion, and fallback values. Runnable historical scripts are therefore not included.

**Alternative:** use the reviewed reference procedures in `README.md` only after correcting the kit and obtaining explicit maintenance authorization.

## B6 — Runtime and functional validation absent

No compilation, installation, module loading, rollback, or GPU P2P test was performed during packaging. Historical P2P claims remain archived evidence, not a new certification.

**Alternative:** conduct a separately authorized GPU verification with SHA-verified backups and a tested rollback plan.

## Notices

The NVIDIA upstream `COPYING`, SPDX inventory, and patch-added-file notice are preserved. Third-party terms remain applicable; the DirectP2P licenses do not relicense NVIDIA material.
