# Lucy 2.1.0 — Packages and Native Extensions

Lucy supports portable Pure-Lucy modules and native C++ extensions. They solve different problems: use a Pure-Lucy package for reusable language code and a native extension when an operating-system API or external native library is required.

## 1. Pure-Lucy package layout

A package can use this structure:

```text
my_project/
└── .lucy/
    └── packages/
        └── mypackage/
            └── src/
                ├── init.lucy
                └── helpers.lucy
```

`src/init.lucy` is the package entry point. Import it by package name:

```lucy
import mypackage
```

Project-local packages take precedence over user-global packages under `$HOME/.lucy/packages` (or `%USERPROFILE%\.lucy\packages` on Windows). The older project `packages/` directory remains a compatibility lookup.

## 2. Standalone tool packages

Command-line tools use a separate `lucy.package` manifest and are not the same as importable library packages. See [Writing and Installing Lucy Tools](WRITING_LUCY_TOOLS.md) for the supported tool manifest, installation commands, discovery order, and `ARGV` contract.

Lucy Core's package workflow is filesystem-based. Remote registry publishing/downloading and automatic transitive dependency solving are not shipped features.

## 3. Native extensions

Native extensions are shared libraries loaded by the Lucy runtime. The public C++ boundary is declared in `include/lucy/extension.hpp`. The extension API supports modules, functions, constants, and native resource-backed objects.

The exported initialization contract is represented by `LUCY_EXTENSION_INIT`. The runtime recognizes platform-appropriate shared-library names, including:

| Platform | Typical extension name |
|---|---|
| Windows | `lucy_<module>.dll` |
| Linux | `liblucy_<module>.so` or `lucy_<module>.so` |
| macOS | `liblucy_<module>.dylib` or `lucy_<module>.dylib` |

## 4. When to use a native extension

Use Pure Lucy when the capability can be expressed using the language and standard library. Use C++ when the feature requires a platform API not exposed by Lucy, an external native library, performance-sensitive native code, or a resource with native lifetime semantics.

`NativeObject` represents a native resource that participates in Lucy member dispatch. It is used by facilities such as sockets, IO, cryptographic resources, and optional SQLite support.

## 5. Extension API design and compatibility

Expose a small public module and prefer Lucy values for ordinary data. Use native objects only when identity, lifetime, or resource state matters. Extensions should target the public extension header rather than private runtime implementation details.

The extension API version is currently `1`. Rebuild extensions when the runtime or public API changes; compatibility across arbitrary interpreter builds is not guaranteed.

## 6. Standard-library metadata

The shipped source standard library is under `stdlib/`. Module metadata is recorded in `stdlib/manifest.json`, including module identity, version, entry point, stability, and declared dependencies. This metadata is descriptive; it does not provide a remote registry, package downloader, automatic updater, or dependency solver.
