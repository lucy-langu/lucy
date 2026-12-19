# Lucy Tooling and Automation

Lucy Core provides script execution, project commands, standalone tool packages, and process APIs for automation.

## Command systems

- **Scripts:** run a source file with `lucy path/to/script.lucy [arguments...]`.
- **Project commands:** declare commands in `lucy.toml` under `[commands]`, then use `lucy commands` or `lucy run <name>`.
- **Standalone tools:** package a command with `lucy.package`, install it using `lucy install-tool`, and invoke its command name after shim setup.

See [REPL and Tooling](REPL_AND_TOOLING.md), [Project Commands](COMMAND_METADATA_AND_BINSTUBS.md), and [Writing Lucy Tools](WRITING_LUCY_TOOLS.md) for details.

## Safe process execution

- Prefer `system.exec(argv, options)` when launching a program with explicit arguments.
- Avoid interpolating untrusted values into shell command strings.
- Validate package names and paths before filesystem mutation.
- Keep package entry paths within their package directory.
- Treat non-zero process status and timeouts as failures.
- Preserve stdout and stderr as separate streams when the API exposes both.

## Performance and testing

Use CTest for the repository regression suite. A focused test is useful during development, but run the complete suite before release. See [Developing Lucy](DEVELOPING_LUCY.md) and [Regression and Release Process](REGRESSION_AND_RELEASE_PROCESS.md).
