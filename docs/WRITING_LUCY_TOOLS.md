# Installing and Writing Lucy Command-Line Tools

Lucy 2.1.0 supports independently executable tools packaged as directories with a
`lucy.package` manifest and a Lucy entry file. Tool discovery and execution are
part of Lucy Core; Paw is not required by the runtime, dispatcher, or command
shim generator.

## Package layout

```text
hello/
├── lucy.package
└── tool.lucy
```

`lucy.package`:

```toml
[package]
name = "hello"
version = "1.0.0"
description = "My first Lucy tool"
type = "tool"

[tool]
entry = "tool.lucy"
command = "hello"
```

`tool.lucy`:

```lucy
println("hello world")
```

The `type` must be `tool`. `entry` is required and is resolved relative to the
package directory. Absolute paths and entries that escape the package root are
rejected. `command` is the executable command name; when omitted by a manifest,
the package name is used. Command names begin with an ASCII letter and contain
only letters, digits, `_`, or `-`.

## Install a package

Lucy Core can install a local tool package without Paw:

```sh
lucy install-tool "/path/to/hello"
```

The command validates the manifest and entry file, copies the package into the
user package directory, and generates command shims. It refuses to overwrite an
existing package directory.

| Platform | User package directory |
|---|---|
| Windows | `%USERPROFILE%\.lucy\packages\<package>` |
| Linux | `$HOME/.lucy/packages/<package>` |
| macOS | `$HOME/.lucy/packages/<package>` |

To regenerate shims after manually copying packages or changing package
metadata:

```sh
lucy install-tool-shims
```

To choose a different shim directory:

```sh
lucy install-tool-shims "/path/with spaces/bin"
```

The default shim directory is `%USERPROFILE%\.lucy\bin` on Windows and
`$HOME/.local/bin` on Unix-like systems. On Windows, shim installation adds this
directory to the current user's PATH registry value. On Linux/macOS, add it to
your shell PATH, for example:

```sh
export PATH="$HOME/.local/bin:$PATH"
```

## Run a tool

Once the shim directory is on `PATH`, run the command directly from any current
working directory, including directories without `lucy.toml`:

```powershell
hello
```

Expected output:

```text
hello world
```

The generated Windows shim is `hello.cmd`; it quotes the Lucy executable path
and forwards arguments using `%*`. Unix-like systems receive an executable
shell shim that forwards arguments with `"$@"`.

Lucy also accepts the command name directly through its own dispatcher, and
retains `lucy tool <name>` as a compatibility form:

```sh
lucy hello
lucy tool hello
```

The generated shim invokes the internal `--tool-command` dispatcher so command
resolution is independent of the current directory and does not accidentally
enter project-command resolution.

## Tool argument contract

Lucy supplies the following prefix through `ARGV`:

| Index | Value |
|---:|---|
| `ARGV[0]` | Absolute path to the Lucy executable |
| `ARGV[1]` | Absolute package directory |
| `ARGV[2...]` | Arguments passed after the command name |

Lucy version and package version are not injected into `ARGV`. A minimal argument-aware entry point reads user arguments from `ARGV[2]` onward. Validate all
user-provided arguments before using them as filesystem paths or shell input.

## Discovery and resolution

The resolver searches in this order:

1. Current project `.lucy/packages` (only when a `lucy.toml` project is found).
2. Current project `.lucy/tools` legacy layout.
3. User-global `.lucy/packages`.
4. User-global `.lucy/tools` legacy layout.
5. Package/tool directories adjacent to the Lucy executable.
6. Installed `share/lucy/packages` and `share/lucy/tools` directories.

The first valid tool for a command name wins. Directories within each root are
processed in lexical order, so same-root duplicates are deterministic; a lower-
precedence duplicate is shadowed with a diagnostic. Invalid manifests, non-tool packages, unsafe entry paths, and missing
entry files are skipped with a diagnostic; they do not prevent unrelated tools
from being discovered. A malformed package is not silently treated as valid.

Tool discovery does not require `lucy.toml`; only the project-local search is
conditional on project detection. Paw is an independent optional package
manager and is not loaded by the tool dispatcher.

## Removing a tool

Remove a user-installed package by package name or command name:

```sh
lucy uninstall-tool hello
```

This removes the matching user package and its generated shim. It does not
remove project-local or installation-wide packages. After manually removing
or changing packages, regenerate the remaining shims with
`lucy install-tool-shims`.

## Troubleshooting

- **`hello` is not recognized**: verify that the shim exists and its directory
  is included in the current process `PATH`; open a new terminal after changing
  PATH.
- **`unknown installed Lucy tool`**: check the command name in `[tool]`, the
  package search path, and whether the manifest declares `type = "tool"`.
- **`tool entry file is missing`**: verify the spelling and case of `[tool].entry`.
- **A project tool runs instead of the global tool**: project-local packages
  intentionally take precedence. Rename one command or remove the shadowing
  package.
- **Arguments containing spaces are split**: use the generated shim rather
  than writing a custom wrapper; the Unix shim uses `"$@"` and the Windows shim
  disables delayed expansion before forwarding `%*`.

## Compatibility and current limits

The existing `lucy.toml` `[commands]` project-command system and
`lucy install-binstubs` command remain separate and supported. They are not
required for package tools. The built-in install workflow copies a validated local package directory into
the user package root. Remote registries, dependency solving, and automatic
package downloads are not provided. Windows shim installation updates the
current-user PATH; Unix-like users configure their shell PATH. Paw may provide
separate package-management features, but is not a runtime dependency.
