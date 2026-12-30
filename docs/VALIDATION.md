# Validation and negative results

## Validation labels

- **CPU verified**: the CPU mock and synthetic analyzer test were executed in this packaging pass; see `VERIFICATION.md` for actual output.
- **Validated historical**: an archived hardware report records a successful configuration. It was not rerun for this package.
- **Indicative summary**: an archived JSON summary is preserved after sanitization, but raw per-turn samples are unavailable for independent reconstruction.
- **Unvalidated**: source or interface is present, but no current GPU execution or build verification was performed.

## Historical hardware summary

The archived dp2p-ce report records the following results for its specific hardware/configuration. The historical campaign hardware focus is NVIDIA RTX 3090 ↔ AMD R9700 communication, including GTT and Direct VRAM/rBAR paths. Model names identify the campaign hardware only; no deployment PCI BDFs or operational identifiers are included. All hardware results below are archived and were not rerun for this package.

| Experiment | Archived result | Scope/limit |
|---|---|---|
| GTT 64 MiB import | `INIT_OK`, `importMode=1` | Historical report; not rerun |
| C++ NVIDIA ↔ HIP AMD ping-pong, 200 rounds | `PP_ERR=0`, `AMD_ERR=0`, `AMD_ST=1`, `VERDICT E2E=OK_0_ERREUR`; RTT median 17.3–18.6 µs with keeper, about 31 µs without | Specific harness and driver stack |
| CE integrity, 256 KiB through 32 MiB | `bad=0/8388608` at each tested size | Historical report; not a current integrity certification |
| Standalone 32 MiB bulk | `bytes=33554432`, `vw_gbps=11.26`, `ws_gbps=6.91`, `bad=0` | Specific link/configuration |
| Bulk + ping-pong coexistence, 200 rounds | `VERDICT E2E=OK_0_ERREUR` | The 1000-round coexistence reconfirmation was not completed in the archived report |

These values are summary evidence, not new measurements. They must not be compared as like-for-like with different harnesses, link widths, memory placements, or payload conventions.

## Negative and unresolved results

- The archived mixed GTT-door/VRAM-payload experiments include failures (`094545`, `105356`); a warm Direct/WA1 run (`105945`) passed 32/32 with `viol=0` and `badp=0`. This does not prove that all mixed placements are safe.
- The warm run does not provide complete evidence of NVIDIA/AMD link restoration. The baseline GTT run records `rc=1` and `nv_restored=0`. No live restoration check was performed here.
- Tag-only did not show a systematic median `rt_ack` gain in the archived optimization campaign; statistical equivalence is not demonstrated.
- The R22b GTT/CE observation is an experimental comparison under its recorded link and harness conditions, not a general bandwidth conclusion.
- Clock64/globaltimer instrumentation has a 1,024 ns quantum in the archived raw samples; this is an instrumentation property, not a claim about all timers.

## Not validated in this package

No GPU benchmark or runtime P2P validation, live link restoration check, privileged escape run, direct-VRAM validation, push-push validation, multi-channel validation, or Radiance integration validation was performed. A clean build of commit `e1df971` passed on an authorized target; the final commit still requires a clean rebuild. The presence of functional source or an example interface is not a runtime validation claim.
