# Contributing to DirectP2P

## Scope and evidence rules

DirectP2P is an experimental source package. Contributions must keep code, documentation, and validation claims aligned.

- Document only APIs and commands that exist in the source. Do not invent engine integrations, compatibility statements, or performance results.
- Distinguish `CPU verified`, `validated_historical_not_rerun`, `indicative summary`, and `unvalidated`. A historical hardware result is not a new GPU certification.
- Never present an estimate as a measurement. Record the payload size, direction, latency boundary, sample count, memory placement, link, driver and patch, and whether raw samples are available.
- Update `metrics_inventory.md` whenever a numeric claim or command parameter changes.
- Do not add credentials, private absolute paths, raw virtual/physical/DMA addresses, deployment BDFs, proprietary binaries, compiled kernel modules, or privileged helper scripts.
- Preserve the license and notice boundaries in `NOTICE.md`, `MANIFEST.json`, and `THIRD_PARTY_NOTICES.md`.

## Development workflow

1. Make a focused change and explain the intended behavior and its scope.
2. Run the CPU checks from the repository root:

   ```sh
   make test BUILD_DIR=build
   python3 results/clock_ab_112748/test_analyze_clock_ab.py
   python3 results/clock_ab_112748/analyze_clock_ab.py \
     results/clock_ab_112748 build/CLOCK_AB_ANALYSIS.json
   ```

3. Review generated analyzer output. Some analyzers write beside their inputs; do not commit generated files unless they are intentionally part of the change.
4. For GPU-related changes, use an authorized target and explicit deployment configuration. Record integrity and synchronization results, and do not claim a GPU validation that was not run.
5. Update the README, integration guide, and metrics inventory when public behavior or numeric claims change.
6. Run `git diff --check`, review the complete diff, and include relevant test evidence.

## Documentation and issue reports

Use the `bug_report.md` and `feature_request.md` templates in `.github/ISSUE_TEMPLATE/`. Reports should include the source commit, exact command, sanitized configuration, expected and actual behavior, and the validation label.

Do not include secrets or operational identifiers in issues. Hardware model names are sufficient for a compatibility report; device BDFs and raw addresses should remain outside the public repository.

## Licensing

The DirectP2P licenses apply only to the material identified by the notices. Third-party components retain their own licenses. Read `NOTICE.md`, `LICENSE`, `LICENSE-commercial.md`, and `THIRD_PARTY_NOTICES.md` before redistributing or relicensing material.
