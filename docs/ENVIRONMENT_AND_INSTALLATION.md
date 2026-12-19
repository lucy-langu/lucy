# Lucy 2.1.0 Environment and Installation

## One configuration file per user

Lucy reads exactly one configuration file: `.lucyrc` in the user's home directory,
like Bash reads `~/.bashrc`. It does not search the current directory, project
parents, the Lucy installation directory, `%APPDATA%`, or `XDG_CONFIG_HOME`.

| Platform | Configuration path |
|---|---|
| Windows | `%USERPROFILE%\.lucyrc` |
| Linux | `$HOME/.lucyrc` |
| macOS | `$HOME/.lucyrc` |

The file is optional. The Windows installer and `install.sh` create it from the
platform template when it is missing, while preserving any existing user file.
For manual setup, copy `packaging/lucyrc.unix` or `packaging/lucyrc.windows` to
the appropriate home path. Lucy uses executable-relative standard-library
defaults when the file is absent. Relative paths are resolved from the home directory.

Example:

```toml
[repl]
prompt = "lucy> "
continuation_prompt = "... "

[paths]
packages = ".lucy/packages"
extensions = ".lucy/extensions"
```

No project `.lucyrc` is generated. Project metadata and dependencies belong in
`lucy.toml` and `lucy.lock`; project-local installed packages live in
`.lucy/packages`.

## Installation layout

The Lucy Core build installs the Lucy runtime, standard library, headers,
documentation, and editor support. `.lucyrc` does not configure or depend on Paw.

On Windows, the Lucy installer installs Lucy, the standard library, headers,
documentation, and editor support. On Unix, executables are under `bin`, the
standard library is under `share/lucy/stdlib`, and native extensions are under
`lib/lucy/extensions`.

## Package locations

| Scope | Location |
|---|---|
| Project-local | `<project>/.lucy/packages` |
| User-global | `$HOME/.lucy/packages` or `%USERPROFILE%\.lucy\packages` |

Project-local packages take precedence over user-global packages. Legacy
`<project>/packages` imports remain readable during migration, but new installs
should use `.lucy/packages`.

## Building Lucy Core

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DLUCY_ENABLE_SQLITE=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$HOME/.local"
```



## Tool command shims

Lucy installs user tool packages under `$HOME/.lucy/packages` (Windows:
`%USERPROFILE%\.lucy\packages`). `lucy install-tool <package-directory>`
installs a validated local package and creates a command shim. On Windows,
shims are written to `%USERPROFILE%\.lucy\bin` and that directory is added
to the current-user PATH. On Linux/macOS, shims are written to `$HOME/.local/bin`;
add that directory to PATH if it is not already present:

```sh
export PATH="$HOME/.local/bin:$PATH"
```

Use `lucy uninstall-tool <package-or-command>` to remove a user tool package
and its shim. This tool lifecycle is part of Lucy Core and does not require Paw.
