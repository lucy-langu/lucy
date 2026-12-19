# Project Commands and Binstubs

Lucy retains the `[commands]` table in `lucy.toml` for project-local command definitions and compatibility with existing projects. This mechanism is separate from standalone `lucy.package` tools.

Example:

```toml
[commands]
check = "scripts/check.lucy"
report = "tools/report.lucy"
```

List the commands and run one from the project root (or a directory beneath it):

```sh
lucy commands
lucy run check
```

Generate terminal launchers for declared project commands:

```sh
lucy install-binstubs
```

Project commands are resolved through the nearest applicable `lucy.toml`. Standalone command-line tools use `lucy.package` and the independent tool resolver; see [Writing and Installing Lucy Tools](WRITING_LUCY_TOOLS.md).
