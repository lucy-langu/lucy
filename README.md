<div align="center">
  <img src="assets/lucy-logo.png" alt="Lucy language logo" width="180" />

  # Lucy

  **A practical, general-purpose programming language.**

  ![Version](https://img.shields.io/badge/version-2.1.0-8A63D2?style=flat-square)
  [![Language](https://img.shields.io/badge/language-C%2B%2B17-00599C?style=flat-square)](https://isocpp.org/)
  [![License](https://img.shields.io/badge/license-MIT-2EA44F?style=flat-square)](https://github.com/lucy-langu/lucy/blob/main/LICENSE)

  Readable syntax · Runtime type contracts · Batteries-included standard library · Interactive REPL
</div>

---

Lucy is a general-purpose language designed for expressive programs, automation, command-line tools, and systems-oriented workflows. It combines a compact, readable syntax with a native runtime, a practical standard library, and first-class support for independently executable Lucy tools.

## At a glance

```lucy
class Task {
    var title: String
    var done: Bool = false

    func initialize(title: String) {
        self.title = title
    }

    func complete() {
        self.done = true
    }
}

func summarize(tasks: Array) -> String {
    let completed = tasks.filter(lambda task => task.done)
    return "Completed ${completed.length()} of ${tasks.length()} tasks"
}

let tasks = [Task.new("Read"), Task.new("Build"), Task.new("Ship")]
tasks[0].complete()
println summarize(tasks)
```

## Why Lucy?

- **Readable language design** — brace-delimited blocks, concise expressions, interpolation, and familiar control flow.
- **Runtime type contracts** — annotations on variables, parameters, return values, and struct fields are checked at runtime.
- **Object-oriented programming** — classes, structs, inheritance, static methods, visibility, and built-in type extensions.
- **Practical standard library** — filesystem, processes, text, data, HTTP, time, cryptography, collections, and optional SQLite support.
- **Interactive development** — a plain-text REPL with history, multiline input, runtime-aware completion, and inspection commands.
- **Automation and tooling** — run scripts and install standalone Lucy command-line tools without requiring a project manifest.
- **Native integration** — a C++ runtime library and native extension interface.

## Quick start

### Build from source

Requirements: a C++17 compiler and CMake.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Run a script or start the REPL:

```sh
./build/lucy hello.lucy
./build/lucy
```

On Windows, run the generated `lucy.exe` from the build directory. Installation instructions and platform-specific paths are in the [Environment and Installation guide](docs/ENVIRONMENT_AND_INSTALLATION.md).

### Your first program

```lucy
func greet(name: String) -> String {
    return "Hello, $name!"
}

println greet("world")
```

Save it as `hello.lucy`, then run `lucy hello.lucy`.

## Language snapshot

```lucy
let name = "Lucy"             # immutable binding
var total = 0                  # mutable binding

for value in [1, 2, 3, 4] {
    total += value
}

func describe(value: Number) -> String {
    return "value=${value}, type=${class_name(value)}"
}

class Counter {
    var value: Int = 0
    func increment() { self.value += 1 }
}

println describe(total)
```

The language includes functions and closures, arrays and maps, ranges, `switch`, `unless`, `repeat ... while`, exceptions, modules, classes, structs, and runtime reflection. Type annotations are runtime contracts, not static compile-time type checking.

## Standard library

Lucy ships standard modules for application helpers, cryptography, data formats, flow/result handling, filesystem operations, HTTP, mathematics, randomness, REPL support, sets, SQLite, system/process operations, text, and time. The exact shipped API is documented in the [Standard Library Reference](docs/STANDARD_LIBRARY.md) and its [module-by-module references](docs/stdlib/).

Core filesystem objects are available directly:

```lucy
println Dir.cwd()
println Dir.entries(".")
println File.read("README.md")
println Path.basename("src/runtime.cpp")
```

SQLite support is optional at build time. Other platform- or environment-dependent APIs are documented with their constraints.

## Standalone tools

Lucy can run and install command-line tools packaged with a `lucy.package` manifest. A tool can be discovered and executed without `lucy.toml` and without a separate package manager:

```sh
lucy install-tool ./hello
hello
lucy uninstall-tool hello
```

See [Writing and Installing Lucy Tools](docs/WRITING_LUCY_TOOLS.md) for the package layout, argument contract, discovery rules, and platform shims.

## Documentation

| Start here | What it covers |
|---|---|
| [Getting Started](docs/GETTING_STARTED.md) | Build, first program, core syntax, and initial exercises |
| [Language Reference](docs/LANGUAGE_REFERENCE.md) | Complete syntax and language behavior |
| [Language Specification](docs/LANGUAGE_SPECIFICATION.md) | Concise normative language contract |
| [Programming Guide](docs/PROGRAMMING_GUIDE.md) | Idioms and common programming tasks |
| [Standard Library](docs/STANDARD_LIBRARY.md) | Shipped modules and practical examples |
| [Built-in Reference](docs/BUILTIN_REFERENCE.md) | Global functions and native value methods |
| [REPL and Tooling](docs/REPL_AND_TOOLING.md) | CLI, REPL, completion, history, and workflow |
| [Debugging and Diagnostics](docs/DEBUGGING_AND_DIAGNOSTICS.md) | Runtime errors, source locations, exceptions, and bug investigation |
| [Writing Lucy Tools](docs/WRITING_LUCY_TOOLS.md) | Standalone command-line tool packages |
| [Environment and Installation](docs/ENVIRONMENT_AND_INSTALLATION.md) | Build and installation layouts, configuration, and paths |
| [Developing Lucy](docs/DEVELOPING_LUCY.md) | Source tree, build, tests, and contribution workflow |
| [Real-world Workflows](docs/REAL_WORLD_WORKFLOWS.md) | End-to-end application patterns |
| [Changelog](CHANGELOG.md) | Release history |

For the complete documentation map, see **[docs/README.md](docs/README.md)**. Runnable examples are in [`examples/`](examples/) and integration projects in [`projects/`](projects/).

## Project status and compatibility

Lucy is actively developed. The implementation and regression tests in the matching source revision define actual behavior; documentation does not imply support for features that are only proposals. Platform-specific behavior should be validated on that platform. See the [2.1.0 verification record](docs/VERIFICATION_2_1_0.md) for the scope and limits of the recorded checks.

## Contributing

Bug reports should include the Lucy version, operating system, exact command, a minimal `.lucy` reproduction, expected and actual output, and relevant stderr. For code changes, add or update a regression test and follow the [developer guide](docs/DEVELOPING_LUCY.md) and [regression process](docs/REGRESSION_AND_RELEASE_PROCESS.md).

## License

Lucy is distributed under the [MIT License](LICENSE).
