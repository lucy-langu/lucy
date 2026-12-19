# Tool Execution Architecture

## Responsibilities

The command-line host (`src/main.cpp`) owns command discovery and process-level
dispatch. The language runtime (`lucy_runtime`) remains responsible for parsing
and executing the selected Lucy source file. Tool metadata is deliberately not
part of project configuration and does not require Paw.

| Component | Responsibility |
|---|---|
| Package metadata reader | Reads `[package]` and `[tool]` values from `lucy.package`. |
| Tool discovery | Enumerates project, user, and installation package roots. |
| Resolver | Selects the first valid matching command according to root precedence. |
| Entry validator | Canonicalizes the entry and rejects absolute or escaping paths. |
| Runtime dispatcher | Supplies the stable tool `ARGV` prefix and calls `lucy::run_file`. |
| Shim generator | Emits platform-specific wrappers that call `--tool-command`. |
| PATH integration | Adds the default Windows user shim directory to the current-user PATH. |

## Resolution precedence

1. Project `.lucy/packages`.
2. Project `.lucy/tools` legacy packages.
3. User `.lucy/packages`.
4. User `.lucy/tools` legacy packages.
5. Executable-adjacent `packages` and `tools` directories.
6. Installed `share/lucy/packages` and `share/lucy/tools` directories.

Project lookup is best-effort. Failure to find a project is not an error and
never prevents user-global or installation-wide lookup. The first valid
command is selected; lower-precedence duplicates are shadowed. Directories
within one root are processed in lexical order, making same-root duplicates
predictable; a diagnostic identifies the shadowed package.

## Manifest contract

The current reader consumes quoted string values in `[package]` (`name`,
`version`, `type`) and `[tool]` (`entry`, `command`). It is intentionally a
small manifest reader, not a complete TOML implementation. `type = "tool"`,
`name`, and `entry` are required. `command` defaults to the package name.

The entry must be a regular file beneath the canonical package directory.
Invalid package directories are skipped and diagnosed so one broken package
does not prevent discovery of other tools.

## Dispatcher contract

A generated shim invokes:

```text
lucy --tool-command <command> [arguments...]
```

The dispatcher resolves the command again at execution time, so shims do not
embed stale package entry paths. The runtime receives this `ARGV` prefix:

| Index | Value |
|---:|---|
| 0 | Lucy executable path |
| 1 | Package root |
| 2 onward | User arguments |

## Platform shims

Windows uses `<command>.cmd`, quotes the Lucy executable path, disables delayed
expansion, forwards `%*`, and propagates `%errorlevel%`. The default shim root
is `%USERPROFILE%\\.lucy\\bin`; `install-tool-shims` registers it in the
current-user Environment `Path` value and broadcasts an environment change.

Linux and macOS use an executable POSIX shell script. It single-quotes the
runtime and command paths and forwards arguments using `"$@"`. The default
shim root is `$HOME/.local/bin`; users must ensure it is on their shell PATH.

## Separation from project commands and Paw

Project commands remain declared in `lucy.toml` and dispatched by the existing
project-command subsystem. Package tools are resolved independently and do not
call `find_project` as a prerequisite. Paw remains an external optional package
manager; this code path does not link to, launch, or require Paw.

## Current limitations

- Manifest parsing supports the string fields described above, not arbitrary
  TOML syntax, arrays, inline tables, or interpolation.
- Core exposes `install-tool` and `uninstall-tool` for local user packages.
  Remote registry downloads and dependency solving are not implemented.
- Unix PATH configuration remains a shell/user responsibility.
- Native Windows compilation, `.cmd` execution, and registry updates require
  Windows-host verification.
