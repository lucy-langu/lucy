# Lucy 2.1.0 — Debugging and Diagnostics

This is the single reference for investigating failures and understanding runtime diagnostics. It combines error behavior, exceptions, object-model errors, source locations, and the project regression workflow.

## 1. Runtime errors and categories

Lucy reports typed runtime errors. Common categories include:

| Category | Typical cause |
|---|---|
| `SyntaxError` | Invalid or incomplete source syntax |
| `NameError` | Undefined variable or name |
| `TypeError` | Runtime value violates a type contract |
| `ArgumentError` | Invalid argument count or call shape |
| `IndexError` | Invalid index for an operation |
| `ValueError` | Invalid value or failed conversion |
| `IOError` | File or stream operation failed |
| `ImportError` | Module loading failed |
| `NoMethodError` | Receiver does not provide the requested method |
| `AccessError` | Method visibility prevents the call |

Native libraries may expose additional operation-specific errors. Messages and exact categories depend on the failing API.

## 2. Runtime type contracts

Type annotations are enforced at runtime for supported declarations and calls:

```lucy
let count: Int = 10

func add(a: Int, b: Int) -> Int {
    return a + b
}
```

Lucy checks typed variable initialization and assignment, function arguments and return values, and typed struct fields. A mismatch raises `TypeError`. Annotations are not static compile-time type checking.

## 3. Exceptions and failure handling

Use `try`, `catch`, `finally`, and `throw` for exceptional control flow:

```lucy
try {
    risky_operation()
} catch error {
    println error
} finally {
    cleanup()
}
```

The `runtime` standard module also provides callback-oriented helpers. See its [module reference](stdlib/runtime.md) for the implemented functions.

In script mode, an uncaught error is reported and the process exits with a non-zero status. In the REPL, the diagnostic is printed and the session attempts to continue. `exit(code)` terminates the process explicitly.

## 4. Source locations and call frames

Lexer and parser diagnostics use token-based line and column coordinates when available. Runtime statements and expression roots retain source coordinates, and errors crossing those nodes can include a source location. User-function failures can append function and caller frames while exceptions unwind.

A diagnostic may resemble:

```text
NameError: undefined variable 'usrname' [Lucy source: app.lucy:8:9]
 --> app.lucy:8:9
  |
8 | println usrname
  |         ^
  at render (app.lucy:4:1)
  at main (app.lucy:1:1)
```

Exact formatting depends on the error path. Native C++ and operating-system stack frames are not exposed as Lucy call frames. Locations are only reported when source metadata is available; native operations may not have a Lucy expression location. Columns are source character positions and may not correspond to terminal display-cell widths for wide Unicode glyphs.

## 5. Object-model errors

Lucy supports single inheritance, instance methods, static methods, explicit `super.method(...)`, and public (default), `protected`, and `private` method visibility. Visibility is enforced for methods, not arbitrary instance fields. Calling an inaccessible method raises `AccessError`; an unknown method raises `NoMethodError`. A non-static instance method cannot be called through a class object.

```lucy
class Animal {
    func speak() { return "animal" }
    protected func family() { return "animal" }
}

class Dog < Animal {
    static func species() { return "dog" }
    private func secret() { return "internal" }
    func speak() { return super.speak() + "-dog" }
    func reveal() { return self.secret() }
}

println Dog.species()
println Dog.new().speak()
```

This is not full Ruby compatibility. Implicit `super`, mixins/traits, refinements, singleton classes, and a complete method-resolution protocol are not implemented.

## 6. Reproducing a bug

A useful bug report includes:

1. Lucy version and operating system.
2. Exact command and working directory.
3. A minimal `.lucy` program that reproduces the problem.
4. Expected output and actual output.
5. Complete stderr or diagnostic output, with secrets removed.
6. Whether it reproduces in a clean build.
7. Relevant build options, such as SQLite support.

Reduce the example without changing the failing behavior. Separate lexer/parser, runtime, standard-library, REPL, tool-dispatch, and build failures.

## 7. Debug build and focused tests

```sh
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug --parallel
ctest --test-dir build-debug --output-on-failure
```

Run a focused test by name or regular expression:

```sh
ctest --test-dir build-debug -R 'interpolation|runtime' --output-on-failure
```

Use a fresh build directory when changing compiler or CMake generator. Do not reuse a MinGW cache for MSVC or vice versa.

## 8. Regression-test expectations

Every bug fix should add or update a regression test that captures the smallest failing input and expected behavior. Where practical, confirm that the test fails before the fix and passes after it. Run the focused test first, then the full CTest suite. Record the platforms and build configurations actually exercised; a Linux pass does not establish Windows or macOS correctness.

## 9. Native and operational boundaries

- Preserve the original OS/library failure when wrapping native errors.
- Do not log secrets, tokens, environment values, or full request headers.
- Keep child-process stdout and stderr behavior distinct.
- Validate filesystem paths and user input before passing them to shell or native APIs.
- Do not claim exact source locations when the runtime has no source metadata for the operation.
- Lucy does not currently provide a source-level interactive debugger or a DAP debugger adapter.
