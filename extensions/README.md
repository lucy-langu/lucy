# Lucy 2.0 Extensions

Lucy 2.0 can load native C++ extensions as dynamic modules.

An extension exports one symbol:

```cpp
LUCY_EXTENSION_INIT {
    api.module("hello")
        .constant("version", "1.0")
        .function("greet", [](lucy::Interpreter &, const std::vector<lucy::Value> &args) {
            return lucy::Value("Hello, " + args[0].to_string());
        });
    return true;
}
```

Build the extension as `lucy_hello.dll`, `liblucy_hello.so`, or `liblucy_hello.dylib` and place it in the directory configured by `paths.extensions` in `.lucyrc`.

`.lucyrc` defines the standard-library, package, and native-extension locations. Lucy also supports project-local `extensions/` directories for development.

Example:

```bash
# Set paths.extensions in ~/.config/lucy/.lucyrc, then copy the module there.
cp liblucy_hello.so "$HOME/Applications/Lucy/extensions/"
```

Then:


Then:

```lucy
import hello
print hello.greet("Lucy")
```

The host keeps loaded extensions alive for the lifetime of the interpreter.
