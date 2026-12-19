# Lucy 2.1.0 — Verification Record

## Scope

Lucy 2.1.0 adds `.lucyrc`-based resource configuration, removes the private Lucy/Paw resource environment variables from the launcher and runtime search model, expands String value methods, moves Paw out of the Lucy Core build and updates Windows installer metadata.

## Verification performed for the externalization update

- CMake configure: passed with Clang 17, C++17, SQLite disabled.
- Lucy Core build: passed with the local no-optimization verification configuration.
- CTest: 69/69 passed, including `63_round2_regressions`, home-only `lucyrc_resource_resolution`, `.lucy/packages` project-local package resolution, and user/project tool discovery.
- The Core build and install tree contain `lucy` and `lucy_runtime`, with no Paw executable or Paw CTest registrations.
- The external Paw launcher was compiled and smoke-tested against the built runtime: help/version, project scaffold, local package installation/import, global archive installation/import, and the parallel CTest runner passed.
- The separate Paw CMake entry configures successfully.
- Native Windows compilation and CTest were not available in this environment. The Windows `Process.exec` handle-inheritance change still requires validation on Windows; Linux success does not certify the reported Windows access violation is resolved.

## Important compatibility notes

- Lucy reads one optional `.lucyrc` from the user home directory only: `$HOME/.lucyrc` or `%USERPROFILE%\.lucyrc`. Relative paths are resolved from that home directory; project and installation `.lucyrc` files are ignored.
- `PATH` is used for executable discovery; resource directories are configured through `.lucyrc`. No `PAW_HOME`, `PAW_RUNTIME`, `LUCY_RUNTIME`, or `LUCY_PATH` variables are required.
- Existing `lucy.toml` project metadata remains supported.
- `String#chars` existed before this release; 2.1.0 adds aliases and complementary byte, line, word, search, prefix/suffix, and padding operations, and synchronizes their documentation and REPL completion.


## Independent tool execution update

- Added `lucy.package`-based tool discovery in the command-line host.
- Tool discovery no longer requires a project; missing `lucy.toml` is treated as an absent optional project scope.
- Added `--tool-command` dispatch, `install-tool` / `uninstall-tool`, and `install-tool-shims` for direct command wrappers.
- Added a CTest integration case covering local package installation/removal, global discovery outside a project, package paths with spaces, direct invocation through PATH, Unix shim invocation and argument forwarding, malformed manifests, and missing entry files.
- Verification in this Linux environment: Clang 17, C++17, SQLite disabled; build succeeded and CTest passed 70/70 tests.
- Windows `.cmd` shim execution and current-user PATH registry integration are implemented but not verified on a native Windows host. macOS is not verified in this environment.
- Package installation remains filesystem-based; remote package download, dependency solving, and uninstall commands are outside this implementation.
- Additional example smoke test: 26 of 28 examples passed with SQLite disabled; the HTTP/network example and SQLite example were skipped explicitly because their external/network and build dependencies were not enabled.
- Documentation validation: all 18 modules listed in `stdlib/manifest.json` have a per-module page; 66 Markdown files (README plus docs) were checked for relative links with zero broken links.
- `sh -n scripts/verify_release.sh` passed.
