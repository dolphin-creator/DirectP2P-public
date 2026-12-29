# NVIDIA patch verification record

Scope: local, CPU-only source and packaging checks. No SSH, root/sudo, reboot, driver modification, compilation, installation, module loading, rollback, or GPU test was performed.

## Verified locally

- Public patch: `patch/x51-import-kernel-v5b-public.patch`.
- Public SHA-256: `994412b56361fb390a798b720b7cc105a5d027651e97b98f7345d24d50c9837a`.
- Original canonical SHA-256 before comment-only confidentiality sanitization: `76c75916963c14c13cb131602456323bf090d51c6af6e974ca2bbb0555960e55`; the original private patch is not included.
- Size and structure: 47,993 bytes, 1,128 lines, 10 `diff --git` files.
- Applicability: `git apply --check` returned `0` for the public patch against a clean checkout of upstream commit `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`. This is not a build or runtime test.
- Sanitization check: exactly six comment lines differ from the original canonical patch; the other 1,122 lines are identical. Code, SPDX notices, and diff structure are unchanged.
- Recovered expected-srcversions reference: 272 bytes, 6 lines, SHA-256 `968fe05c1f3fc86e250e571d0f754cc482e422c5e3a5816f0eef27fdca18b808`.
- The included NVIDIA `COPYING` and SPDX inventory are preserved with the patch.

## Not verified

- The target module is not included and its reported metadata was not independently recomputed.
- Compilation, installation, module loading, restoration, and functional P2P verification were not run.
- HIP compilation is unavailable in this environment because `hip/hip_runtime.h` is absent; this is an environment limitation, not a passing HIP build.
- Historical session/tag manifests are incomplete or inconsistent and are not used as deployment seals.

See `TEST_MATRIX.md` for the item-by-item status and `BLOCKERS.md` for alternatives.
