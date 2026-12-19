# `repl_cli` module

`repl_cli` is a preview-level pure-Lucy controller for the interactive REPL. It
imports `repl` and `runtime` and exports `start()`.

## `start()`

Starts the interactive loop using the native host adapter functions
`__repl_read_line`, `__repl_eval`, and `__repl_history`. It supports multiline
brace-delimited input and catches runtime exceptions so the session can
continue.

Recognized commands in this implementation:

| Command | Behavior |
|---|---|
| `:quit`, `:exit` | Leave the REPL. |
| `:reset` | Clear the current multiline input buffer. |
| `:clear` | Clear the terminal screen. |
| `:history` | Display host-maintained input history. |
| `:vars`, `:vars --all`, `:functions` | Display runtime global bindings. |
| `:modules` | Display discovered modules and their paths. |
| `:help`, `:help <topic>` | Display REPL help. |
| `:about` | Display the REPL banner. |
| `:version` | Display the Lucy version. |

The controller is intended for Lucy's interactive host and is not a standalone
terminal implementation. Its stability is `preview` in `stdlib/manifest.json`.
