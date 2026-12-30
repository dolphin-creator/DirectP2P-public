# Metrics inventory

## Scope and labels

This inventory covers every distinct quantitative performance or validation claim, and every numeric API or command parameter, used in `README.md` and `INFERENCE_INTEGRATION.md`. Repeated occurrences share a row. Section numbering and source line references are not metrics.

- `validated_historical_not_rerun`: an archived hardware result that was not rerun for this package.
- `CPU verified`: a local CPU-only check, not GPU validation.
- `source contract`: a value defined by source code or configuration, not a measurement.

No estimate is presented as a measurement.

## Historical hardware metrics

The label for all rows in this table comes from `results/historical_validated.json`, line 3.

| Value used | Location in drafts | Source file and lines | Scope and limit |
|---|---|---|---|
| 200 rounds | `README.md`, archived ping-pong row | `results/historical_validated.json` lines 12–16; `docs/VALIDATION.md` line 17 | C++ NVIDIA ↔ HIP AMD ping-pong; specific historical harness; `validated_historical_not_rerun` |
| RTT median 17.3–18.6 µs with keeper | `README.md`, archived ping-pong row | `results/historical_validated.json` lines 12–16; `docs/VALIDATION.md` line 17 | Round-trip median for the specific historical harness and driver stack; not one-way latency and not rerun |
| About 31 µs without keeper | `README.md`, archived ping-pong row | `results/historical_validated.json` lines 12–16; `docs/VALIDATION.md` line 17 | Approximate archived round-trip value without keeper; not one-way latency and not rerun |
| 256 KiB through 32 MiB | `README.md`, archived CE integrity row | `results/historical_validated.json` lines 18–23; `docs/VALIDATION.md` line 18 | Historical integrity sizes; not a current certification |
| `bad=0/8388608` | `README.md`, archived CE integrity row | `results/historical_validated.json` lines 18–23; `docs/VALIDATION.md` line 18 | Archived integrity result at each tested size; not a current certification |
| 32 MiB standalone bulk (`33554432` bytes) | `README.md`, archived bulk row | `results/historical_validated.json` lines 26–30; `docs/VALIDATION.md` line 19 | Standalone bulk for a specific historical link and configuration; `validated_historical_not_rerun` |
| `vw_gbps=11.26` | `README.md`, archived bulk row | `results/historical_validated.json` lines 26–30; `docs/VALIDATION.md` line 19; direction defined by `src/dp2p_test_e2e.cpp` lines 465–478 | System memory → imported window for the archived standalone bulk; not a general bandwidth ceiling |
| `ws_gbps=6.91` | `README.md`, archived bulk row | `results/historical_validated.json` lines 26–30; `docs/VALIDATION.md` line 19; direction defined by `src/dp2p_test_e2e.cpp` lines 465–478 | Imported window → system memory for the archived standalone bulk; not a general bandwidth ceiling |
| `bad=0` | `README.md`, archived bulk row | `results/historical_validated.json` lines 26–30; `docs/VALIDATION.md` line 19 | Archived integrity result for that bulk only; not a current integrity certification |
| 200 rounds coexistence | `README.md`, archived coexistence row | `results/historical_validated.json` lines 32–38; `docs/VALIDATION.md` line 20 | Bulk + ping-pong coexistence; specific archived harness |
| 1000-round reconfirmation not completed | `README.md`, archived coexistence row | `results/historical_validated.json` lines 32–38; `docs/VALIDATION.md` line 20 | Explicit negative scope statement; not a measurement |
| 64 MiB GTT import | `README.md`, archived GTT row | `results/historical_validated.json` lines 5–10; `docs/VALIDATION.md` line 16 | Historical GTT import report; not a current certification |

## Numeric API and command parameters

| Value used | Location in drafts | Source file and lines | Scope and label |
|---|---|---|---|
| `importMode=1` | `README.md`, GTT path and system-RAM discussion; `INFERENCE_INTEGRATION.md`, memory-path table | `src/dp2p_link.hpp` lines 38–44; `src/dp2p_link.cpp` lines 57–68 and 73–100; `src/dp2p_ce.cpp` lines 485–493 | GTT import source contract; CPU tests do not validate hardware |
| `importMode=0` | `README.md`, system-RAM discussion, architecture table, and limitations; `INFERENCE_INTEGRATION.md`, memory-path table | `src/dp2p_link.cpp` lines 64–68; `src/test_dp2p_link_lifecycle.cpp` lines 46–50 | High-level `Link` rejects direct mode; dedicated benchmark sources are separate |
| `--bulk-mib=32` | `README.md`, GPU smoke command | `src/dp2p_test_e2e.cpp` lines 28–30, 67–68, and 447–480 | Example command parameter, not a measurement; current GPU path is unvalidated |
| `--keep=0` | `README.md`, GPU smoke command | `src/dp2p_test_e2e.cpp` lines 39, 82, and 98 | Disables the optional keeper for the example; source contract |
| 32 MiB `bulkSubmit` maximum and default `bulkChunk` | `INFERENCE_INTEGRATION.md`, adapter responsibilities | `src/dp2p_link.hpp` lines 40 and 86–90; `src/dp2p_link.cpp` lines 233–251 | API chunking and request-size contract, not a benchmark result |

## Numeric identifiers, not metrics

These digit-bearing names are identifiers, not performance values; they are listed so that numeric text in the drafts remains traceable.

| Identifier | Source file and lines | Meaning |
|---|---|---|
| NVIDIA RTX 3090 and AMD R9700 | repository `README.md` lines 1–3 and 14–18 | historical hardware focus, not a current compatibility certification |
| X51 v5b | `nvidia/README.md` lines 1 and 9–20 | separate NVIDIA source-patch identifier |
| C2 | `docs/ARCHITECTURE.md` lines 27–41; `src/dp2p_link.hpp` lines 23–29 | fixed partner protocol name and window layout |
| `CL_DEVICE_0` | `src/dp2p_ce.hpp` line 51; `src/dp2p_ce.cpp` lines 82–84 and 455–459 | NVIDIA RM device class identifier |
| `clock_ab_112748` | `results/clock_ab_112748/` and `docs/REPRODUCTION.md` lines 7–17 | archived campaign directory used by the CPU analyzer commands |

## Commands and verification sources

| Command | Purpose | Source and evidence |
|---|---|---|
| `make test BUILD_DIR=build` | build and run CPU mock, link/session lifecycle, and fake-CUDA keeper tests | `Makefile` lines 26–41; `verification/mock_test.log`, `verification/lifecycle_test.log`, and `verification/keeper_test.log` |
| `python3 results/clock_ab_112748/test_analyze_clock_ab.py` | test the archived clock analyzer on synthetic CPU data | `results/clock_ab_112748/test_analyze_clock_ab.py`; `verification/analyzer_test.log` |
| `python3 results/clock_ab_112748/analyze_clock_ab.py results/clock_ab_112748 build/CLOCK_AB_ANALYSIS.json` | reanalyze archived clock JSON and write to a build directory | `results/clock_ab_112748/analyze_clock_ab.py` lines 138–156; `verification/clock_analysis.log` |
| `make gpu BUILD_DIR=build` | build the existing C++/HIP programs; runtime validation is separate | `Makefile` lines 43–55; `docs/REPRODUCTION.md` lines 36–40 |
| `./build/dp2p_e2e --smoke --bulk-mib=32 --keep=0` | authorized-target bulk integrity smoke example; not executed during packaging | `src/dp2p_test_e2e.cpp` lines 64–109 and 447–480 |

## Maintenance rule

When a numeric claim or command parameter changes, update this inventory in the same change. Record the source file and lines, the measurement or API scope, the validation label, and whether raw samples are available. Do not replace a source value with an estimate.
