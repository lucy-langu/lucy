# Lucy Tooling and Packages

## Separation of responsibilities

Lucy Core provides the interpreter, runtime, standard library, native-extension interface, and standalone tool discovery/dispatch. Independently executable Lucy tools are described by `lucy.package`; their execution does not require `lucy.toml` or an external package manager.

See [Writing and Installing Lucy Tools](WRITING_LUCY_TOOLS.md) for package layout, installation, argument forwarding, and platform shims. See [Tool Execution Architecture](TOOL_EXECUTION_ARCHITECTURE.md) for resolver precedence and dispatcher behavior.

## Package locations

- Project-local packages: `<project>/.lucy/packages/`
- User-global packages: `$HOME/.lucy/packages/` or `%USERPROFILE%\.lucy\packages/`
- Legacy tool directories: `.lucy/tools/` at project or user scope
- Project metadata and pinned dependencies: `lucy.toml` and `lucy.lock`

Project-local packages take precedence over user-global packages. The older project `packages/` directory remains a compatibility lookup for imports; new tool packages should use `.lucy/packages`.

## User configuration

Lucy reads one optional user configuration file: `$HOME/.lucyrc` on Linux/macOS or `%USERPROFILE%\.lucyrc` on Windows. Project and installation directories do not override it. See [Environment and Installation](ENVIRONMENT_AND_INSTALLATION.md).

## Current boundaries

Tool installation in Lucy Core is filesystem-based. Remote registry publishing/downloading and transitive dependency solving are not part of the shipped core tool workflow.
