# Lucy

**Version 2.1.0**

Lucy is a general-purpose programming language implemented in C++17 with runtime type contracts for annotated values and functions. It focuses on readable brace-delimited source, a compact expression system, a practical standard library, and an interactive REPL.

## Example

```lucy
let name = "Lucy"
var count = 0

func greet(value: String) -> String {
    return "Hello $value"
}

for i in [1, 2, 3] {
    count += i
}

unless name == "" {
    print(greet(name))
}

print(count ?? 0)
```

## Highlights

- brace-delimited blocks
- `let` and `var` bindings
- case-sensitive identifiers
- functions with defaults, variadics, named arguments, and type annotations
- arrays and maps with multiline literals
- multiline function calls
- lambdas and closures
- `switch` and `repeat ... while`
- `unless` negative conditionals
- `??` nil coalescing
- classes and structs
- exceptions with `try/catch/finally`
- modules and selective imports
- HTTP, TCP, DNS, filesystem, persistent SQLite connections and prepared statements, crypto, time, text, data, and process APIs
- plain-text interactive REPL with live Tab completion, history, and runtime inspection commands
- built-in type extensions such as `class String { ... }` without imports
- module-path introspection through `:modules`, `:where`, and `modules_info()`
- shared `lucy_runtime` for third-party C++ extensions
- dynamic native module loading
- project-local Pure-Lucy packages under `.lucy/packages/`

## Standard library

Lucy 2.1.0 loads its standard modules automatically. The main modules (`app`, `crypto`, `data`, `flow`, `fs`, `http`, `math`, `random`, `repl`, `result`, `runtime`, `set`, `sqlite`, `system`, `text`, and `time`) are available without a user-written `import`. Explicit `import` remains supported for compatibility and for user modules/packages.

## Extending built-in types

Built-in values can be extended with normal class syntax:

```lucy
class String {
    func shout() -> String {
        return self.upper() + "!"
    }
}

println "hello".shout()
```

The same mechanism applies to `Int`, `Double`, `Bool`, `Array`, `Map`, and the other built-in types.

## Documentation

The documentation is organized into focused references:

- [Documentation map](docs/README.md) — navigation and source-of-truth policy.
- [Getting Started](docs/GETTING_STARTED.md) — installation and first programs.
- [Language Reference](docs/LANGUAGE_REFERENCE.md) and [Language Specification](docs/LANGUAGE_SPECIFICATION.md) — syntax and semantics.
- [Programming Guide](docs/PROGRAMMING_GUIDE.md) — progressive language and application workflows.
- [Standard Library](docs/STANDARD_LIBRARY.md), [Built-in Reference](docs/BUILTIN_REFERENCE.md), and [API Inventory](docs/STANDARD_LIBRARY_API_INVENTORY.md) — shipped APIs.
- [Per-module references](docs/stdlib/) — API pages for the shipped standard-library modules.
- [REPL and Tooling](docs/REPL_AND_TOOLING.md) — CLI, REPL, completion, and editor workflow.
- [Writing and Installing Lucy Tools](docs/WRITING_LUCY_TOOLS.md) — package manifests, local installation, command shims, and troubleshooting.
- [Tool Execution Architecture](docs/TOOL_EXECUTION_ARCHITECTURE.md) — discovery, precedence, dispatcher ABI, and platform shims.
- [Developer Guide](docs/DEVELOPING_LUCY.md) and [Implementation Architecture](docs/IMPLEMENTATION_ARCHITECTURE.md) — source layout, build, runtime, tests, and contributions.
- [Changelog](CHANGELOG.md) and [2.1.0 Verification](docs/VERIFICATION_2_1_0.md) — release changes and verified platform scope.
- [Runnable examples](examples/) and [integration projects](projects/) — executable samples.
- `scripts/verify_release.sh` — clean CMake build, CTest, and eligible examples (network examples are skipped; SQLite examples depend on the build option).

## Core filesystem objects

The filesystem APIs are available through import-free, Ruby-inspired core facades as well as the lowercase compatibility modules:

```lucy
println Dir.cwd()
println Dir.entries(".")
println File.read("README.md")
println Path.basename("src/runtime.cpp")
```

`Dir`, `File`, and `Path` are core runtime objects. They delegate to the same filesystem implementation as `fs`, so there is no second implementation or behavior drift. Explicit imports remain supported for compatibility and user-defined modules, but are not required for these core objects.


## Project commands and binstubs

Declare project commands in `lucy.toml` under `[commands]`, then use `lucy commands` or `lucy run <name>`. To create terminal launchers for all declared commands, run `lucy install-binstubs`. See [Command Metadata and Binstubs](docs/COMMAND_METADATA_AND_BINSTUBS.md).


## Official toolchain



## External package manager: Paw

Paw is a separate tool, not part of Lucy Core. The normal Lucy build never
creates or installs `paw.exe`. Build Lucy Core with:

```sh
cmake -S . -B build -DLUCY_ENABLE_SQLITE=ON
cmake --build build --parallel
cmake --install build --prefix "$HOME/.local"
```

Paw has its own build entry and lifecycle: see [`external/paw/README.md`](external/paw/README.md).

To install an independently executable tool without Paw, run `lucy install-tool <package-directory>`. Lucy validates and copies the package, generates a command shim, and on Windows registers the default shim directory in the current-user PATH. On Linux/macOS, add `~/.local/bin` to your shell PATH. Run the tool directly by its declared name (for example, `hello`) and remove it with `lucy uninstall-tool hello`. See [Writing and Installing Lucy Tools](docs/WRITING_LUCY_TOOLS.md) and the [Tool Execution Architecture](docs/TOOL_EXECUTION_ARCHITECTURE.md). Legacy `~/.lucy/tools/<name>/main.lucy` tools remain supported.

