# Lucy Ecosystem Tooling (2.1.0)

## Separation of responsibilities

Lucy Core is the interpreter, runtime, compiler, standard library, and public
native-extension API. It does not build, install, bundle, or test Paw. A normal
Lucy build produces `lucy` and `lucy_runtime` only.

Paw is an independent command-line tool. Its source and its own CMake entry point
are under `external/paw/`; see [`external/paw/README.md`](../external/paw/README.md).
It may link against the Lucy runtime, but it is not a built-in `lucy` subcommand
or a directory discovered by `lucy tools`.

Manually authored Lucy tools are discovered from project-local `.lucy/tools/`,
user-global `~/.lucy/tools/`, and installation `tools/` directories. See
[Writing a Lucy Tool](WRITING_LUCY_TOOLS.md) for the minimal layout and argv contract.

## Package locations

- Project-local packages: `<project>/.lucy/packages/`
- User-global packages: `$HOME/.lucy/packages/` or `%USERPROFILE%\.lucy\packages/`
- Project metadata and pinned dependencies: `lucy.toml` and `lucy.lock`

Project-local packages take precedence over user-global packages. New packages
should use `.lucy/packages`; the older project `packages/` directory remains a
read-only compatibility lookup during migration.

## User configuration

Lucy reads one optional configuration file per user: `$HOME/.lucyrc` on Linux
and macOS, or `%USERPROFILE%\.lucyrc` on Windows. Project and installation
directories do not contain or override another `.lucyrc`.

## Performance

The repository test workflow in Paw delegates to CTest when run in a configured
Lucy checkout, allowing parallel scheduling. For arbitrary projects or explicit
test paths, Paw retains its per-script runner. This avoids serial interpreter
startup for the main Lucy test suite.

Remote registry publishing/downloading and transitive dependency solving remain
specifications, not production services in this source snapshot.
