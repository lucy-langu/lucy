# Lucy 2.1.0 — REPL, CLI, Tooling, Packages, and Developer Workflow

This document is the operational manual for using Lucy every day. It combines the former REPL, CLI, package, testing, editor, limits, and tooling references so users do not have to search through small disconnected files.

## 1. CLI

The current CLI forms are:

```text
lucy <file.lucy> [arguments...]
lucy -i
lucy --interactive
lucy -h
lucy --help
lucy -v
lucy --version
lucy commands
lucy run <command> [arguments...]
lucy install-binstubs [directory]
lucy tools
lucy install-tool <package-directory>
lucy uninstall-tool <package-or-command>
lucy install-tool-shims [directory]
lucy -e <code> [arguments...]
lucy --check <file.lucy>
```

With no program argument, Lucy starts the REPL.

Command-line arguments are available as both `ARGV` and `argv` in Lucy code.

`-e` executes inline source and `--check` validates source without running it. Project commands are declared under `[commands]` in `lucy.toml`; see [Command Metadata and Binstubs](COMMAND_METADATA_AND_BINSTUBS.md). Independent package tools use `lucy.package` and do not require a project manifest or Paw; see [Writing and Installing Lucy Tools](WRITING_LUCY_TOOLS.md).

An uncaught script error is reported by the CLI and results in a non-zero process status. In the REPL, errors are printed and the interactive session continues when possible.

## 2. The REPL

Start it with:

```text
lucy
```

The default prompt is provided by the editable `stdlib/repl.lucy` library. The banner and prompts use plain text with no ANSI color styling to avoid inconsistent rendering in Windows consoles. The editor still uses terminal cursor-control sequences for line editing; these are not color codes. The native editor can fall back to a native prompt if that library cannot be loaded.

### REPL commands

| Command | Action |
|---|---|
| `:help` | Show REPL help |
| `:clear` | Clear the terminal and current input buffer |
| `:history` | Show recent history |
| `:version` | Show Lucy version |
| `:about` | Show the plain-text banner |
| `:reset` | Cancel a pending multiline input buffer |
| `:vars` | List user-defined global variables with values and runtime types |
| `:vars --all` | Include runtime, module, and built-in bindings in the listing |
| `:functions` | List built-in functions, user functions, and visible module methods |
| `:modules` | List discovered `.lucy` modules and filesystem paths |
| `:where <name>` | Show a module path or inspect a binding's runtime origin |
| `:methods <Type>` | List known methods for a built-in type or user class |
| `:quit`, `:exit` | Exit |
| `Ctrl-D` | Exit when the input buffer is empty |

`:where` reports exact paths for discoverable modules and source-file-defined functions/classes. Interactive definitions do not retain source-line metadata, so they are identified as interactive rather than assigned a fabricated location. `:modules` lists `.lucy` files found in configured module search paths; it is not a complete operating-system filesystem index.

### Language help

The REPL loads `repl.lucy` and exposes:

```lucy
help()
help "array"
help "modules"
help "exceptions"
repl.commands()
repl.topics()
```

The help system is itself Lucy code, which means its user-facing wording can evolve without changing the C++ interpreter.

## 3. Completion

Completion is a runtime feature, not a static list of documentation names.

### 3.1 What can be completed

At the top level, completion includes:

- language keywords;
- global builtins;
- builtin type classes;
- variables/functions/classes in the current environment and parent environments;
- module names exposed in the environment.

After `.`, completion resolves the actual runtime object and lists:

- module fields and public functions;
- class methods and inherited methods;
- instance fields and methods;
- array methods;
- string methods;
- map methods;
- number methods;
- members of chained expressions when the intermediate value can be resolved without executing arbitrary user code.

Examples:

```text
lucy> fs.<Tab>
lucy> text.u<Tab>
lucy> values.<Tab>
lucy> point.x.to_<Tab>
```

### 3.2 Tab behavior

- If there is one candidate, the first Tab completes it immediately.
- If there are multiple candidates, the first Tab completes the longest common prefix when possible.
- The next Tab prints the sorted candidate list; later Tabs cycle through candidates.
- Editing the line or moving the cursor resets the completion cycle.
- Candidates are sorted and deduplicated.
- Completion never intentionally executes arbitrary user expressions.
- Moving the cursor, editing the line, or navigating history resets the completion cycle.

### 3.3 Why completion is runtime-driven

Lucy ships a sizeable standard library. A manually maintained completion list inevitably becomes stale. The runtime now treats module objects and live environments as the source of completion candidates. This means a new public function added to a Pure-Lucy module becomes discoverable without adding another C++ completion entry.

Public classes/constants/helper objects exported by a module are also completable. Native extensions that expose members through the normal module/instance representation participate in the same completion path.

## 4. Line editing

The interactive editor supports:

| Key | Behavior |
|---|---|
| Up / Down | history navigation |
| Left / Right | cursor movement |
| Home / End | line boundaries |
| Delete / Backspace | character editing |
| Ctrl-A / Ctrl-E | beginning/end |
| Ctrl-K | delete to end |
| Ctrl-U | delete to beginning |
| Tab | completion |
| Ctrl-D | exit on empty input |

The editor stores up to 1000 history entries.

## 5. History files and platforms

Windows uses:

```text
%USERPROFILE%\\.lucy_history
```

Unix-like systems use:

```text
$HOME/.lucy_history
```

The editor uses platform-native terminal APIs:

- Windows: console input and Win32 console configuration.
- Linux/macOS and other POSIX systems: `termios`/TTY handling.

When stdin is not an interactive terminal, Lucy falls back to ordinary line-oriented input. This is important for scripts, CI, pipes, and redirected input.

## 6. Multiline REPL input

The REPL tracks brace depth and changes from the primary prompt to the continuation prompt while a block remains open:

```text
lucy> func greet(name) {
...     println "Hello, $name"
... }
```

Input is then parsed as one buffer. A syntax error does not permanently damage the next REPL prompt; the current buffer is reset after the attempt.

## 7. Command-line tools

Lucy supports two distinct command systems:

- **Project commands** are declared in `lucy.toml` under `[commands]` and run
  through `lucy run <name>` or generated project binstubs.
- **Independent package tools** use a `lucy.package` manifest and run directly
  by command name after installation and shim registration. They do not require
  `lucy.toml` or Paw.

Install a local tool package with `lucy install-tool <package-directory>`.
This validates the manifest and entry file, copies it to the user package root,
and generates a command shim. List discovered tools with `lucy tools`; remove a
user package with `lucy uninstall-tool <package-or-command>`. Use
`lucy install-tool-shims` to regenerate shims. See [Writing and Installing Lucy
Tools](WRITING_LUCY_TOOLS.md) and [Tool Execution Architecture](TOOL_EXECUTION_ARCHITECTURE.md).

Legacy `tools/<name>/main.lucy` directories remain supported for compatibility.


## 8. Packages

The runtime recognizes project-local packages at `.lucy/packages/<name>/src/init.lucy` and user-global packages at `~/.lucy/packages/<name>/src/init.lucy`. Paw is an external CLI under `external/paw/`; it supports local-source package installation, update, listing, verification, and removal. The current workflow does not implement a remote registry or enforce a complete `lucy.toml` package manifest schema.

A practical source package can look like:

```text
my_project/
├── src/
│   ├── init.lucy
│   ├── parser.lucy
│   └── utils.lucy
├── examples/
└── tests/
```

Use normal Lucy imports from the project environment. Local package commands are available, but registry downloads, transitive dependency resolution, and package publishing are not shipped.

## 9. Native extensions

Native extensions are shared libraries loaded through the extension API.

Platform naming:

| Platform | Typical extension name |
|---|---|
| Windows | `lucy_<name>.dll` |
| Linux | `liblucy_<name>.so` or `lucy_<name>.so` |
| macOS | `liblucy_<name>.dylib` or `lucy_<name>.dylib` |

The runtime searches project-local extension roots and extension roots configured in the single home-directory `~/.lucyrc`.

The exported entry point is:

```cpp
extern "C" bool lucy_extension_init(lucy::ExtensionAPI& api);
```

The current public API version is `1`. Extensions should be rebuilt when the runtime changes in ways that affect the API/ABI; there is no promise of permanent ABI stability.

## 10. Testing

Lucy uses CTest for the regression suite. Tests are ordinary `.lucy` programs plus native tests where C++ behavior is being exercised.

From a fresh build directory:

```text
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DLUCY_ENABLE_SQLITE=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

The suite currently includes language, lexical, semantics, standard-library, numeric-conversion, built-in type extension, module-path discovery, and REPL-completion coverage. The release verification script also runs every shipped `examples/*.lucy` program.

When adding a language feature, add a focused regression test and run the complete suite.

## 10. Editor integration

The repository contains editor-related files, but Lucy 2.1.0 still does not ship a production language server (LSP), formatter, or debugger protocol. The LSP architecture is specified in [LSP Specification](LSP_SPEC.md); editor syntax assets remain editor configuration, not an LSP implementation.

## 11. Troubleshooting by symptom

### `SQLiteError: Lucy was built without SQLite support`

Reconfigure with:

```text
-DLUCY_ENABLE_SQLITE=ON
```

and make sure SQLite3 development libraries are available.

### Completion shows nothing

Check whether the expression before `.` can be resolved in the current environment. Completion is intentionally advisory and will not execute arbitrary expressions to guess their result.

### REPL behaves like ordinary stdin

Lucy falls back to line input when stdin is not a TTY. This is expected when piping input or running in some CI/terminal environments.

### A standard module is missing

The shipped standard modules are loaded automatically, but optional SQLite support may be absent. Use `modules_info()` to inspect resolved module paths.

## 12. Cross-platform expectations

Lucy aims to keep language semantics identical across Windows, Linux, and macOS. Platform-specific differences are confined primarily to:

- terminal input implementation;
- shared-library extension suffixes;
- OS/process functions in `system`;
- filesystem path representation;
- availability of optional native dependencies such as SQLite.

Application code should prefer `fs`, `system`, `text`, and other standard modules instead of embedding OS-specific shell assumptions.

### Known editor limitations

- No syntax highlighting, bracket-pair highlighting, inline diagnostics, or completion documentation popup.
- No multiline cursor editing or persistent multiline history entries; each physical line is stored separately.
- Completion is advisory and may not infer every dynamic expression.
- Terminal cursor controls and display-cell widths vary by terminal; the REPL no longer emits ANSI color styling, but Windows behavior still needs native-console testing.
- `Ctrl-C` cancels buffered source; it is not a general-purpose interrupt for a running Lucy program.


## Lucy-native ecosystem commands

The repository provides first-party Lucy scripts for project scaffolding, local package management, native extension scaffolding, build orchestration, and project test execution. REPL module completion includes project-local packages found beneath the nearest `lucy.toml` root. See [Ecosystem Tooling](ECOSYSTEM_TOOLING.md) for commands and limitations. For process automation, prefer `system.exec(argv, options)` over shell command strings; it keeps arguments separate, captures stdout/stderr independently, and enforces a timeout.


For the 2.0.7 diagnostics and stabilization workflow, see [Debugging and Diagnostics](DEBUGGING_AND_DIAGNOSTICS.md) and [Regression and Release Process](REGRESSION_AND_RELEASE_PROCESS.md). The LSP specification is not an executable server.


## Built-in method discovery

The REPL completes the shared Object protocol (`to_s`, `inspect`, `type`, `is_a?`, and related methods) on values, plus type-specific String, Array, Map, and Number methods. `:methods Type` lists the built-in protocol and native methods known for a built-in type. `:help object`, `:help array`, `:help string`, `:help map`, and `:help number` describe the corresponding contracts. Completion is advisory; `respond_to?(name)` is the runtime capability check.
