# Lucy 2.1.0 Documentation

This directory is the user and developer documentation for Lucy 2.1.0. It is organized by task and subject so each topic has one clear home.

> **Source of truth:** the source code and regression tests shipped with the same revision define implemented behavior. A proposal, historical report, or roadmap item is not a supported feature unless it is implemented and tested.

## Learning Lucy

1. [Getting Started](GETTING_STARTED.md) — build Lucy, run a first program, and learn the core constructs.
2. [Language Reference](LANGUAGE_REFERENCE.md) — syntax, lexical rules, values, expressions, control flow, functions, classes, and modules.
3. [Language Specification](LANGUAGE_SPECIFICATION.md) — concise language contract and semantic rules.
4. [Programming Guide](PROGRAMMING_GUIDE.md) — practical idioms, collections, text, files, processes, and application patterns.
5. [Real-world Workflows](REAL_WORLD_WORKFLOWS.md) — complete examples for common engineering tasks.

## Using Lucy

| Guide | Scope |
|---|---|
| [REPL and Tooling](REPL_AND_TOOLING.md) | CLI commands, interactive REPL, completion, history, and project commands |
| [Writing and Installing Lucy Tools](WRITING_LUCY_TOOLS.md) | Standalone tool packages, manifests, installation, shims, and `ARGV` |
| [Tool Execution Architecture](TOOL_EXECUTION_ARCHITECTURE.md) | Tool discovery, resolution order, dispatch, and platform launchers |
| [Environment and Installation](ENVIRONMENT_AND_INSTALLATION.md) | Build prerequisites, installation layout, `.lucyrc`, and resource paths |
| [Packages and Extensions](PACKAGES_AND_EXTENSIONS.md) | Module imports, package lookup, and native extensions |
| [Debugging and Diagnostics](DEBUGGING_AND_DIAGNOSTICS.md) | Errors, exceptions, source locations, runtime frames, and debugging workflow |

## API reference

| Reference | Scope |
|---|---|
| [Standard Library](STANDARD_LIBRARY.md) | Narrative guide to shipped standard modules |
| [Built-in Reference](BUILTIN_REFERENCE.md) | Global functions and native methods on built-in values |
| [Standard Library API Inventory](STANDARD_LIBRARY_API_INVENTORY.md) | Cross-module API index |
| [Per-module API pages](stdlib/) | Functions, classes, and methods grouped by module |
| [Core API contract](contracts/core_api.json) | Machine-readable contract for the documented core filesystem facade |

## Contributing and maintenance

- [Developing Lucy](DEVELOPING_LUCY.md) — repository structure, build, tests, native extensions, and contributions.
- [Implementation Architecture](IMPLEMENTATION_ARCHITECTURE.md) — lexer, parser, runtime, values, and execution boundaries.
- [Regression and Release Process](REGRESSION_AND_RELEASE_PROCESS.md) — how to reproduce, test, and verify changes.
- [History and Migration](HISTORY_AND_MIGRATION.md) — compatibility notes for existing code.
- [Changelog](../CHANGELOG.md) — user-visible release history.
- [2.1.0 Verification](VERIFICATION_2_1_0.md) — recorded checks and platform limitations.
- [Architecture Decision Records](adr/README.md) — accepted implementation decisions.

## Runnable material

- [`../examples/`](../examples/) — small executable examples, numbered by topic.
- [`../projects/`](../projects/) — larger integration examples.

## Per-module references

`app` · `crypto` · `data` · `flow` · `fs` · `http` · `math` · `random` · `repl` · `repl_cli` · `result` · `runtime` · `set` · `sqlite` · `string` · `system` · `test` · `text` · `time`.

The per-module pages are maintained references, not generated output. When a shipped API changes, update the relevant module page and the consolidated API reference in the same change.

## Documentation conventions

- Commands and paths are shown in fenced code blocks and are platform-qualified where necessary.
- Examples are intended to be runnable unless explicitly marked as fragments or environment-dependent.
- Runtime type annotations are described as runtime contracts, not static type checking.
- Optional features, such as SQLite build support, are labelled as optional.
- Unsupported proposals and superseded implementation reports are not listed as current user documentation.
