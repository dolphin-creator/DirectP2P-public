# NVIDIA X51 v5b test and verification matrix

Status labels are deliberately narrow: `VERIFIED` means checked locally during consolidation or packaging; `REPORTED` means recorded in an existing artifact but not independently recomputed; `NOT RUN` means not executed.

| Element | Status | Evidence and limit |
|---|---|---|
| Public patch identity | VERIFIED | `patch/x51-import-kernel-v5b-public.patch`: SHA-256 `994412b56361fb390a798b720b7cc105a5d027651e97b98f7345d24d50c9837a`; 47,993 bytes; 1,128 lines; 10 modified upstream files. Original canonical SHA-256 before comment-only sanitization: `76c75916963c14c13cb131602456323bf090d51c6af6e974ca2bbb0555960e55`; the original private patch is not included. | Only comments containing deployment or hardware identifiers were generalized; code and SPDX notices are preserved. |
| Patch applicability | VERIFIED | `git apply --check` returned 0 against clean upstream commit `c8bff5400e2fc8bda4cb9a141fb596aad607a35f`. No source repository was modified. |
| Expected-srcversions reference copy | VERIFIED locally | SHA-256 `968fe05c1f3fc86e250e571d0f754cc482e422c5e3a5816f0eef27fdca18b808`; the original remote file was not independently recomputed. |
| Target module identity | REPORTED | Existing artifacts report SHA-256 `612228ffba782df7b99b1043b93b5733de839e4dfa19ef16f717d0f7ca3fbd82`, version `615.71.09`, vermagic `7.0.0-44-generic`, and srcversion `E83FD1CE7F2153EC8CE198B`. The module is not included and was not recomputed locally. |
| Historical manifests | FAILED / not used | Existing session and tag manifests contain missing files and mismatches. They are not used as deployment seals. |
| Build gate artifacts | NOT AVAILABLE | `gate_build_x51.sh`, `GATE_OK`, and `BUILD_MANIFEST_x51.txt` were not recovered as valid artifacts. |
| Compilation | NOT RUN | Requires the exact upstream source and target kernel headers. |
| Installation | NOT RUN | Requires a corrected, hash-sealed kit and an authorized maintenance window. |
| Module loading | NOT RUN | No `modprobe`, `rmmod`, or driver load was performed. |
| Rollback / restoration | NOT RUN | Requires a verified baseline backup and a corrected procedure; the historical fallback value is inconsistent and is not reused. |
| Functional P2P verification | NOT RUN | No new GPU test was performed. Historical P2P claims remain archived evidence only. |
| SSH, root/sudo, reboot, driver changes, GPU benchmarks | NOT RUN | Not performed or authorized by this packaging pass. |

The patch and its notices are included for review and reproduction. Their inclusion does not assert that a driver installation or GPU path has been validated.
