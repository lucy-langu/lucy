# Lucy Ecosystem Verification

## Lucy Core

- Top-level CMake builds `lucy` and `lucy_runtime`; no Paw target is defined.
- Paw-specific tests are not registered with CTest.
- User configuration is read from the one home file: `~/.lucyrc` or `%USERPROFILE%\.lucyrc`.
- Project-local packages resolve from `.lucy/packages`; global packages resolve from `~/.lucy/packages`.

## External Paw

- Source and build entry: `external/paw/`.
- Command modules: `external/paw/commands/*.lucy`.
- Paw dispatches directly to the selected Lucy command module instead of starting a second Lucy process for every command.
- `paw test` uses parallel CTest in a configured Lucy checkout; otherwise it falls back to its portable per-script runner.

## Verification status

The Linux C++ build and CTest suite were run during this refactor. The full suite
contains 68 tests, with no Paw-specific tests. The Windows process-handle changes
require a native Windows build and rerun of `63_round2_regressions`; Linux success
does not certify Windows behavior.
