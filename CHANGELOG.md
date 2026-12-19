# Changelog

## Unreleased

- Fixed bare string interpolation so trailing punctuation is not consumed as part of a variable name (for example, `"$index."` now produces `"7."`); dotted member interpolation such as `"$profile.name"` remains supported. Added regression coverage for GitHub issue #3, including the reported `formatReportLine` pattern.

- Separated Paw from Lucy Core: the top-level CMake build no longer creates, installs, or tests `paw.exe`; Paw has its own build entry under `external/paw/`.
- Removed all Paw-specific CTest registrations and removed the Paw-specific CMake test scripts from the Lucy Core test suite.
- Moved Lucy configuration to one home-directory file (`~/.lucyrc` or `%USERPROFILE%\.lucyrc`); project and installation `.lucyrc` files are no longer searched or generated.
- Unified package storage under project-local `.lucy/packages/` and user-global `~/.lucy/packages/`, with project-local packages taking precedence.
- Added manual project-local and user-global Lucy tool discovery under `.lucy/tools/`, with project tools taking precedence.
- Changed Paw's native launcher to dispatch directly to command modules, avoiding an extra Lucy process startup for ordinary commands.
- Made `paw test` delegate to parallel CTest in a configured Lucy checkout, retaining the per-script runner for other projects.
- Restricted Windows `Process.exec` child-handle inheritance to the required standard handles to prevent inherited pipe ends from keeping readers alive.
- Added Windows regression checkpoints around stdin piping, inherited terminal execution, recursive globbing, and regex safety.
- Added call-site locations to runtime diagnostics and regression coverage for definition/call-site reporting.

- Raised the default call depth from 16 to 1000; the CLI runs the interpreter on a 256 MB stack and deep nesting now raises `RecursionError` instead of crashing.
- Fixed a crash on `INT64_MIN % -1`.
- Fixed every `math.*` function recursing forever after `import math`.
- Released scopes kept alive only by their own local functions. Closures that escape and are later dropped can still leak.
- Fixed `paw` failing when started through `PATH`.
- `SSLSocket`, `SSLContext`, `Certificate`, `RSA` and `Cipher` now raise `NotSupportedError` instead of pretending to work.
- SQLite is enabled by default (system package, or the amalgamation in `third_party/sqlite`).
- Maps keep insertion order (also instance fields, JSON, YAML and SQLite rows).
- `Array.sort(compare)` now uses the comparison function; `first(n)`, `last(n)`, `count()` and `count(predicate)` added; `round(digits)` works.
- Built-in String, Array, Map and Number methods reject wrong argument counts instead of ignoring them.
- `random.float()` was missing its native function; `random.sample` returned too many items. The standard library no longer overwrites the `result` module (and similar) by assigning to it without `var`.
- `http` only accepts `http://` and `https://` URLs (no `file://`, `ftp://`, ...) and reports curl failures as `HTTPError`.
- `break`, `continue` and `return` outside their statements give a `SyntaxError` instead of `std::exception`.
- Errors raised inside a module show the module's own source line.
- `println -5` and `println [1, 2]` parse as calls (also `print` and `eprint`).
- Regular expressions work on characters (UTF-8, e.g. Persian) instead of bytes; `replace_regex` accepts `\1`..`\9` for capture groups.
- Exceptions: `throw` accepts class instances (`class MyError < Exception {}`), `catch MyError as e` matches by class including subclasses and gives the instance; `catch` for text errors now matches the start of the message, and the caught text no longer carries the location/traceback. `finally` now also runs when the `catch` block throws or returns.
- Arithmetic: `%` takes the sign of the divisor (like Python/Ruby/Lua/Perl); `**` on integers is exact and raises `OverflowError` instead of becoming a float.
- Syntax: trailing commas in array, map and call lists; a line starting with `.method()` continues the expression above it.
- Loops and ranges: `for i in a..b` no longer builds an array; `range()` and `a..b` are limited to 20,000,000 items (`RangeError`); `for key, value in map` iterates maps.
- New methods. Array: `unique`, `flatten`, `chunk`, `group_by`, `find_index`, `sort_by`, `zip`, `shuffle`, `sample`, `partition`, `tally`, `flat_map`. Map: `pick`, `omit`, `invert`, `transform_values`, `select`/`filter`, `reject`. String: `partition`, `center`, `is_digit?`, `is_alpha?`, `split()` on whitespace, `"ab" * 3`. Number: `gcd`, `lcm`, `sign`, `digits`, `divmod`, `times`. `upper`/`lower` handle non-ASCII letters. Method lists (REPL help, completion, `respond_to?`) now come from one table.
- `to_s()` is used when an instance is printed, converted with `str()`, interpolated or shown in a list; `<`, `<=`, `>`, `>=` use an instance's `compare(other)`. `Time`, `Date`, `DateTime` and `Set` use both.
- `system.exec` takes a `stdin` option on POSIX and Windows.
- `fs.glob` supports `[abc]`, `[a-z]`, `[!x]` and `**`; new `fs.stat`, `fs.mtime`, `fs.is_symlink`.
- JSON integers beyond 64 bits parse as doubles instead of failing.
- Crypto: `hexdigest`/`digest`/`base64digest`/`hmac` take an algorithm (`sha256`, `sha512`, `sha1`, `md5`); new `crypto.random_bytes`, `random_hex`, `token`, `uuid`, `secure_compare`, `pbkdf2`. The `random` module is not for secrets; use `crypto`.
- Security: HTTP scratch files live in a private directory with an unguessable name; extension module names are limited to letters, digits and `_`; regex patterns that repeat a repeating group (like `(a+)+`) are rejected instead of hanging; base64 no longer relies on signed overflow.
- Tools: `import test` (`test.run`, `test.equal`, `test.raises`, ...); `lucy -e "code"`; `lucy --check file.lucy`.
- `paw` runs its subcommands attached to the terminal (new `inherit` option of `system.exec`), so `paw new` shows its question and `paw build`/`paw run` show output as it happens; before, the output only appeared after the command ended and `paw new` looked frozen. `paw new` without a name prints the usage, and `paw list` explains when there are no packages.

## 2.1.0

- Added `.lucyrc` configuration with project, user, and installation precedence for standard-library, package, extension, cache, Paw, and REPL defaults.
- Removed the Lucy/Paw private environment-variable bootstrap; Paw receives runtime and tool paths from its native launcher, while executable discovery uses the platform `PATH`.
- Added String APIs for character arrays, byte access, line/word splitting, substring counting, prefix/suffix operations, padding, blank/ASCII checks, and last-index lookup.
- Synchronized Lucy 2.1.0 and Paw 0.3.0 metadata and added platform-specific installed `.lucyrc` layouts.
- Added regression coverage for Unicode string operations and configuration-based module lookup.

## 2.0.7 — Windows and Paw ecosystem maintenance

- Hardened Windows filesystem path identity comparisons for case-insensitive paths.
- Corrected the Windows CLI binstub regression test to preserve quoted paths and spaced arguments.
- Added a Windows Inno Setup installer with all-users and current-user installation modes.
- Kept the Windows runtime, Lucy standard library, and Paw command modules together in one relocatable install tree.
- Moved the unprivileged Linux installer fallback to `~/Applications/Lucy` instead of scattering application files under `~/.local`.
- Added Paw project-type selection for Lucy projects and native C++ extensions, plus non-interactive `--template` support.
- Added `paw pack` to produce portable `.tar.gz` library packages.
- Synchronized the Paw version string with the Lucy runtime version at bootstrap.


## 2.0.7 — Ecosystem architecture, diagnostics, and stability
- Fixed dotted module resolution so imports such as `from lists.linked_list import LinkedList` map to nested source paths on all supported platforms; added a regression test for selective imports from a three-level module path.
- Fixed out-of-tree CTest execution by explicitly injecting the source-tree `LUCY_PATH` into all new ecosystem integration tests; verified the Lucy build frontend from a build directory outside the repository.
- Preserved the caller working directory for globally invoked scaffolding commands while keeping project-bound tools rooted at their owning project; added an end-to-end global `lucy-new` Binstub regression test.
- Project command execution now uses the owning project root as its working directory, so global Binstubs can invoke project tools from unrelated terminal directories with consistent relative-path behavior.
- Hardened the Lucy-native local package manager against path-like names in a tampered lockfile, made package listing deterministic, and added rollback-safe staging for package removal and lockfile replacement.
- Added `[commands]` project metadata in `lucy.toml`, with `lucy commands` and `lucy run <name>` dispatch.
- Added cross-platform Binstub generation through `lucy install-binstubs` (POSIX shell launchers and Windows `.cmd` files), including argument forwarding and project-bound command execution.
- Added project-relative command path validation, duplicate-command rejection, missing-entry diagnostics, and path traversal protection.
- Exposed first-party repository tools through the root `lucy.toml` command table; removed three duplicate Python tool implementations in favor of their Lucy-native counterparts.
- Updated project scaffolding to emit `start` and `test` command metadata and the Lucy 2.0.7 toolchain constraint.
- Made Lucy test-runner output deterministic by sorting discovered test files.
- Added CLI integration coverage for command listing, dispatch, argument forwarding, Binstub installation/execution, duplicate metadata, missing entries, and path traversal.
- Expanded clean Linux CTest verification from 53 to 57 tests; all 57 pass. Documentation examples: 15 pass, 2 environment-dependent examples skipped.

- Fixed Windows `Process.exec` handling for `cmd.exe /c` and `/k`: shell command operands are passed as raw command text instead of CRT-quoted argv tokens, preserving spaces and shell operators.

- Defined the Lucy Package Registry architecture: package identity, immutable releases, manifest metadata, publishing workflow, API shape, artifact integrity, and trust boundaries.
- Defined deterministic dependency resolution: SemVer constraints, transitive graph solving, conflict reporting, source overrides, and a versioned lockfile contract.
- Defined the Language Server Protocol architecture: JSON-RPC stdio transport, shared parser/diagnostics, capability tiers, incremental documents, UTF-16 range conversion, and editor security boundaries.
- Added a debugging and diagnostics handbook covering reproducible reports, subsystem triage, source-position correctness, and regression-first fixes.
- Added a regression/release process and an explicit shipped-versus-specified ecosystem status matrix.
- Synchronized current release metadata to 2.0.7 across the version file, CMake project, CLI/runtime version output, standard-library manifest, and core API contract.
- No intentional language syntax, grammar, or runtime semantic expansion is part of this release.
- Important: remote registry service/client, transitive dependency solver, and production LSP server are specified but not implemented in this source archive. Existing local-source package management remains the supported workflow.
- Release verification is pending until the checklist in `docs/VERIFICATION_2_0_7.md` has been executed on clean supported platforms.

## Unreleased — Lucy ecosystem expansion

- Replaced the maintained Python repository utilities with Lucy-native standard-library documentation generation, manifest/version management, and documentation-example verification.
- Added `system.exec(argv, options)` for direct child-process execution without a shell, separate stdout/stderr capture, exit status, PID, working-directory selection, and enforceable timeouts.
- Added Lucy-native project scaffolding, local-source package management with add/update/remove operations and lockfile verification, native C++ extension scaffolding, a project test runner, and CMake/CTest orchestration.
- Added project-root discovery from `lucy.toml`, automatic project-local package imports and native extension search paths, and package-aware REPL module completion.
- Added process-execution and project-local package-resolution regression coverage; expanded ecosystem documentation.
- Remote package registries, dependency solving, signed package metadata, native binary distribution, and an LSP/formatter/linter are still roadmap items and are not claimed as implemented.

## 2.0.6 — String semantics, interpolation, and documentation consistency

- Fixed string range indexing: `text[0..4]` returns five UTF-8 code points, while `text[0...4]` returns four; negative endpoints and out-of-bounds clamping follow the documented range rules.
- Fixed direct string indexing to operate on UTF-8 code-point boundaries, including negative indexes, rather than raw bytes.
- Added string iteration for `for`/`foreach`; each iteration yields one UTF-8 code point and the optional index is zero-based.
- Added full expression interpolation using `${...}`, including function calls such as `${system.platform()}` and expressions such as `${10 + 20}`. `$name` and dotted member-path shorthand remain supported.
- Corrected the language reference, which previously claimed expression interpolation was unsupported despite its implementation and tests. Synchronized getting-started examples, changelog, runtime/API version metadata, and release verification notes.
- Preserved the Windows `NOMINMAX` build fix and conservative call/nesting limits from the 2.0.5 hardening work.
- Added regression tests for string range indexing, Unicode-aware string iteration, and expression interpolation.
- Validation recorded for this source bundle: Linux build and CTest run. Windows/MSVC must be confirmed by CI before claiming Windows verification.

## 2.0.5 — Windows/MSVC build fix and stack-safety regression fixes

- Fixed `for`/`foreach` over strings: each iteration now yields one UTF-8 code point and the optional index is zero-based.
- Added regression coverage for ASCII and Unicode string iteration.
- Fixed string range indexing: `text[0..4]` now returns the first five code points instead of only the first character; `...` remains end-exclusive.
- Made direct string indexing use UTF-8 code-point boundaries, including negative indexes, rather than returning a single raw byte.
- Reduced the default interpreted-call depth to 16 to stay conservative on Windows/MSVC Debug stacks.
- Reduced the runtime-hardening regression test depth to 8 so it verifies the language-level `RecursionError` path without depending on native stack capacity.
- Added full expression interpolation with `${...}`, including function calls such as `${system.platform()}`; retained `$name` and dotted member-path interpolation.
- Added regression tests for arithmetic, method calls, module function calls, and map expressions inside interpolation.
- Defined `NOMINMAX` for the `lucy_runtime` target on Windows so Windows SDK `min`/`max` macros cannot corrupt calls to `std::min` and `std::max`. This addresses the MSVC compilation cascade in `runtime.cpp` and `stdlib_native.cpp`.
- Updated the project, runtime, CLI, installer message, standard-library manifest, and core API contract version metadata to `2.0.5`.
- This fix is based on the reported Windows GitHub Actions log. A native Windows/MSVC run must still confirm the workflow is green.

## 2.0.4 — Round 2 audit follow-up

- Snapshot-based array callback and `for` iteration prevents iterator invalidation when callbacks mutate the source array.
- Added bounded recursive rendering/equality and checked numeric behavior for `int(double)`, integer `sum`, `abs`, and exponentiation.
- Clamped date month shifts to the last valid day of the target month.
- Added validation for `Math.clamp`, `Math.average`, and `random.sample`.
- See `docs/AUDIT_FOLLOWUP_2_0_4.md` for scope and unresolved audit items.

## 2.0.3 — Core object-oriented APIs and diagnostics

- Added import-free `Dir`, `File`, and `Path` global objects, delegating to the existing `fs` and `system` APIs for consistent behavior.
- Added useful `NameError` suggestions for likely misspellings of visible variables and global names.
- Added regression tests for core filesystem facades and typo diagnostics.
- Updated version constants, CLI output, core API reference, error guide, examples, and release verification record.
- Full structured runtime stack traces and precise source spans for every runtime error remain future work; this release does not claim Ruby-level diagnostic parity.

## 2.0.2 — REPL usability, introspection, and documentation synchronization

- Removed ANSI color styling from the REPL banner and prompts to avoid Windows color-rendering problems; retained only terminal control sequences required for editing.
- Changed Tab completion to expand a unique/common prefix first, show candidates on the next Tab, and cycle through candidates on subsequent Tabs.
- Added REPL commands `:vars`, `:functions`, `:modules`, `:where <name>`, and `:methods <Type>` for live runtime inspection.
- Made completion include user-added methods on built-in types such as `String` and `Int`, while hiding internal `__*` builtins from top-level completion.
- Added runnable examples and regression tests for built-in type extensions and module path introspection; corrected REPL and language reference docs to match implementation.
- Prevented module discovery from treating arbitrary executable parent directories as Lucy library roots.
- Fixed `len(string)` to count UTF-8 code points, made `float(string)` reject trailing junk/non-finite values, and implemented the documented `Map.length()`/`Map.size()` methods.


## 2.0.1 — Reliability, documentation, and REPL polish

- Fixed UTF-8 code-point behavior for core string length/index/slice/reverse methods.
- Prevented empty-pattern replacement hangs and made numeric conversions reject trailing junk.
- Corrected CSV record/quoting behavior and JSON surrogate-pair decoding.
- Made `Benchmark` measure Lucy callbacks rather than executing shell commands.
- Hardened `OptionParser`, added `--name=value`, and improved REPL styling, topic help, Ctrl-C reset, UTF-8 editing, Ctrl-L, and Ctrl-W.
- Added regression tests, source-indexed per-module API pages, and runnable CSV/JSON/SQLite projects.

## 2.0.0 Changelog

## 2.0.0 — Runtime, language, library, and tooling consolidation

### Language

- Brace-delimited blocks are the current block syntax.
- The language is case-sensitive.
- Runtime type contracts are enforced for variables, parameters, returns, and typed struct fields.
- Hexadecimal integer literals (`0x` / `0X`) are supported.
- Binary integer literals (`0b` / `0B`) are supported.
- Numeric digit separators are supported in valid positions.
- Quoted map keys are supported.
- Expression lambdas are supported.
- Empty blocks are supported.
- `??` supports nil/missing-value fallback behavior.
- `println` provides newline-terminated output.
- `exit(code)` provides explicit process termination.
- Structs provide typed aggregate values with methods.
- Range expressions support inclusive `..` and exclusive `...` forms.
- Array range indexing supports negative endpoints.
- Indexed `for`/`foreach` bindings expose value and zero-based index.
- `range(start, stop, step)` provides numeric iteration values.
- Numeric conversion helpers provide binary, hexadecimal, and octal formatting, including optional zero-padding.
- Number methods provide `to_binary`, `to_hex`, and `to_octal`.

### Runtime and object model

- Built-in types can be reopened through ordinary `class Type { ... }` declarations.
- Built-in extension methods receive the actual value as `self`.
- Standard modules shipped with Lucy are loaded automatically at interpreter startup.
- The runtime exposes a reusable shared library.
- Native extension loading works through the public C++ extension boundary.
- Native resource-backed objects participate in member dispatch.

### Standard library

- The standard library is organized into flat modules: `app`, `crypto`, `data`, `flow`, `fs`, `http`, `math`, `random`, `repl`, `result`, `runtime`, `set`, `sqlite`, `system`, `text`, and `time`.
- Internal `__*`/private helpers remain implementation details rather than public application API.
- SQLite remains optional at build time.

### REPL and tooling

- Interactive history and line editing are supported.
- Member completion supports dotted paths and cycles through multiple candidates with repeated Tab presses.
- Completion inventories include current built-ins and standard modules.

### Packaging and extensions

- Pure-Lucy packages use `packages/<name>/src/init.lucy` as their entry point.
- `LUCY_PATH` is the main configurable resource root.
- The public C++ extension API is exposed through `include/lucy/extension.hpp`.

### Removed from the current public surface

- `echo` is not a 2.0 output builtin.
- The old `end` block terminator is not the current block syntax.
- The earlier hardware simulator concept is not part of the 2.0 core.
- Old deep standard-library namespace examples are not current API.

Historical details and migration guidance are in `HISTORY_AND_MIGRATION.md`.

## 2.0.3 — core class APIs and stdlib release metadata

- Made `File`, `Dir`, and `Path` actual core class objects whose class methods delegate to the canonical `fs` and `system` module functions.
- Enabled class-body extensions such as `class File { func helper() { ... } }` to modify the same global core class instead of creating an unrelated facade.
- Preserved explicit imports of `fs`, `system`, `text`, `time`, and all other standard-library modules.
- Added `stdlib/manifest.json` with independently versioned module metadata and `tools/stdlib_manager.py` to list, verify, and update module versions.
- Expanded documentation for the core class API, module versioning policy, and honest limits of current runtime diagnostics.
- Added a regression test for core class extension, filesystem API behavior, and lowercase module imports.
- Fixed the CMake environment for the name-error suggestion test so it can locate the standard library in an out-of-tree build.

### Known limitations

- Per-module versions are metadata and release tooling; there is not yet a remote registry, automatic downloader, dependency solver, or transactional updater.
- Runtime exceptions do not yet all retain exact AST source spans, so full line/column/caret diagnostics and complete call stacks remain unfinished.
- Native Windows and macOS verification has not been performed as part of this change.

## 2.0.3 — object model, source-aware runtime errors, and ecosystem hardening

- Added `super.method(...)` parent dispatch for instance methods, preserving the current receiver and starting lookup at the defining class's parent.
- Added `static`, `public`, `protected`, and `private` method modifiers; runtime access checks distinguish `AccessError` from missing-method failures.
- Added source locations to parsed statement/expression roots and runtime diagnostics, including a source excerpt/caret and function frames with declaration locations where available.
- Added an object-model regression suite and a diagnostic regression that checks runtime line/column output.
- Added atomic `stdlib_manager.py install-source` updates with SemVer validation, downgrade protection, rollback on manifest verification failure, and dependency constraint checks.
- Added a GitHub Actions matrix for Debug/Release builds and tests on Linux, Windows, and macOS. The matrix is CI configuration; native platform results are only confirmed after those jobs actually run.
- Added `docs/OBJECT_MODEL_AND_DIAGNOSTICS.md` and a machine-readable core API contract at `docs/contracts/core_api.json`.


## 2.0.3 — audit-driven runtime hardening

- Added a configurable interpreter call-depth limit (`LUCY_MAX_CALL_DEPTH`) and a `RecursionError` instead of allowing uncontrolled recursive calls to exhaust the native stack.
- Made array/map stringification and equality cycle-safe; arrays/maps compare structurally, while instances and callable/class values use identity semantics.
- Added a 512-level nesting limit to JSON parsing, expression parsing, and unary operators.
- Added checked int64 addition/subtraction/multiplication, checked floating-point-to-integer conversion, safe shift-count validation, and integer-literal range diagnostics.
- Replaced unsafe string argument extraction across native API arguments with language-level `TypeError` diagnostics.
- Changed `Dir.rmdir` to be non-recursive by default; recursive deletion now requires an explicit boolean opt-in.
- Removed implicit current-working-directory and source-directory native extension lookup; configured installation roots and `LUCY_PATH` remain supported.
- Replaced the strong environment registry with weak references and periodic pruning, preserving shutdown cycle breaking without retaining every temporary environment for the interpreter lifetime.
- Added audit regression coverage for cycles, recursion limits, integer overflow, shifts, random ranges, JSON nesting and safe directory removal.

### Audit items still open

This is a targeted hardening pass, not closure of the entire attached audit. Remaining high-priority work includes complete removal of all unchecked variant access (especially non-string map-key and non-callable initialization paths), closure-cycle ownership without shutdown-time cleanup, full checked numeric semantics including all casts and unary/power edge cases, iterator/range safety, `finally` correctness, typed exception objects and catch semantics, complete token spans, binary-safe file APIs, HTTP hardening/native TLS, module caching, and Windows/macOS execution evidence. See `docs/AUDIT_FOLLOWUP_2_0_3.md` for status.




## Lucy 2.0.7 — Paw toolchain consolidation

- Added Paw 0.1.0 as a separately built and installed executable.
- Moved first-party project, build, test, local package, extension, stdlib, and docs commands under `tools/paw/`.
- Removed repository-level per-tool Binstub command registrations; retained low-level project `[commands]` compatibility in Lucy.
- Added 22 Lucy-level helpers each to `fs`, `system`, `data`, and `text`; bumped those module versions to 1.1.0.
- Added dedicated tests and API documentation for all four modules.
- Added Paw CLI, project scaffold, local package workflow, and installed-prefix integration checks.
- Linux verification: 64/64 CTest tests passed; documentation examples 15 passed, 2 environment-dependent skips.
- Windows/macOS and SQLite-enabled verification remain pending.

## 2.1.0 — Independent tool package execution

### Added
- Core discovery and local installation/removal of tool packages described by `lucy.package` manifests (`lucy install-tool`, `lucy uninstall-tool`).
- Direct command dispatch for package tools without requiring `lucy.toml` or Paw.
- Package-relative entry validation, including rejection of absolute paths and paths that escape the package root.
- User/project/installation package search with deterministic precedence and compatibility for legacy `tools/<name>/main.lucy` directories.
- Cross-platform command shim generation through `lucy install-tool-shims`; Windows emits `.cmd` shims and Unix-like systems emit executable shell shims.
- Windows current-user PATH registration for the generated shim directory.
- Regression coverage for independent package discovery, no-project execution, paths containing spaces, invalid manifests, and generated shim execution.

### Changed
- Project discovery is now optional during tool discovery. A missing `lucy.toml` no longer aborts global tool lookup.
- The default user shim directory is `~/.lucy/bin` (or `%USERPROFILE%\\.lucy\\bin` on Windows).

### Compatibility and limitations
- Existing `lucy.toml` `[commands]` and `lucy install-binstubs` behavior remain separate and supported.
- Existing legacy `main.lucy` tool directories remain discoverable.
- Tool package installation in this implementation is filesystem-based: place a package directory in a supported package root, then run `lucy install-tool-shims`. Remote registry downloads, dependency solving, and package removal commands are not implemented by this core change.
- Linux build and tests are verified in the current environment. Native Windows compilation and runtime behavior require a Windows CI/host run; Windows shim generation and PATH registry code have not been executed here.
