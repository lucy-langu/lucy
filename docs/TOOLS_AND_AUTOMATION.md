# Lucy Tooling and Automation

## Lucy Core and external tools

Lucy Core contains no Paw executable or Paw CTest cases. Its top-level CMake
project builds and installs the interpreter and runtime library only. Generic
Lucy tool discovery remains available for tools deliberately installed under a
`tools/<name>/main.lucy` directory, but Paw is not stored there and is not
discovered by `lucy <tool>`.

Paw is maintained separately under `external/paw/` and has its own build entry.
See [`external/paw/README.md`](../external/paw/README.md) for standalone build
instructions.

## Package locations

- Project-local package source: `.lucy/packages/<name>/src/init.lucy`
- User-global package source: `~/.lucy/packages/<name>/src/init.lucy`
- Project dependency metadata: `lucy.toml` and `lucy.lock`

Project-local packages take precedence over global packages. New installs should
use these `.lucy` locations.

## Safety rules for tools

- Execute external programs with `system.exec(argv, options)`, not interpolated shell command strings.
- Validate project/package names before filesystem mutation.
- Keep package entry paths within the package directory.
- Use temporary files and replacement for lock/manifest updates.
- Treat non-zero process status and timeouts as failures.
- Keep Paw's command implementation in its own project; do not make Lucy Core
  responsible for Paw's lifecycle.

## Performance notes

For a configured Lucy checkout, `paw test` delegates to CTest with parallel
scheduling. For projects without a CTest build tree or when explicit test paths
are supplied, Paw uses its portable per-script runner.
