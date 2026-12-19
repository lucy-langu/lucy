# Paw (external tool)

Paw is maintained and built separately from Lucy Core. The Lucy top-level
CMake project does not define, build, install, or test a `paw.exe` target. Paw's
C++ launcher selects a command module and executes it in the current interpreter,
so normal Paw commands avoid the previous extra Lucy process startup.

To build Paw from this source checkout, configure this directory directly:

```sh
cmake -S external/paw -B build-paw -DCMAKE_BUILD_TYPE=Release
cmake --build build-paw --config Release --target paw
```

The standalone Paw executable links to the Lucy runtime library. Install or
place the Lucy runtime beside Paw before running it. Paw's command scripts
remain in this directory and are not discovered as built-in Lucy tools.

Global packages are stored in `~/.lucy/packages` (Windows: `%USERPROFILE%\.lucy\packages`).
Project-local packages are stored in `.lucy/packages` inside each project.

## Test-runner performance

When run at the root of a configured Lucy checkout (with `build/CTestTestfile.cmake`
present and no explicit test directory/executable arguments), `paw test` delegates
to CTest with parallel scheduling. Set `LUCY_BUILD_DIR` to use a differently named
CMake build directory. For arbitrary Lucy projects or an explicit test directory,
it retains the portable per-script runner. This avoids serial interpreter
startup overhead in the main Lucy repository without changing the general CLI contract.
