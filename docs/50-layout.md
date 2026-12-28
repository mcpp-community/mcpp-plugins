# `layout-cargo` and `layout-xmake`

Plugins that place the products of every build in the directories another tool writes them to, for a project whose scripts, editor settings or habits name those paths. The engine's own path, `target/<target>/<profile>/bin/`, stays.

## Use

```toml
[build-dependencies]
mcpp.plugins = { version = "0.33.0", features = ["layout-cargo"] }
```

The feature alone is enough. A project with a `build.mcpp` calls the plugin there:

```cpp
import mcpp;
import mcpp.layout.cargo;

int main() { return mcpp::layout::cargo::apply() ? 0 : 1; }
```

A workspace states the version and the feature once, in `[workspace.dependencies]`, and each member takes it with `mcpp.plugins.workspace = true` under its `[build-dependencies]`.

## Where the products stand

| feature | module | a build for this machine | a build for another target |
|---|---|---|---|
| `layout-cargo` | `mcpp.layout.cargo` | `target/debug/`, `target/release/` | `target/<target>/debug/`, `target/<target>/release/` |
| `layout-xmake` | `mcpp.layout.xmake` | `build/<platform>/<architecture>/debug/`, `.../release/` | the same, of that platform |

The profile `dev` has the other tool's name for it, `debug`; any other profile keeps its own. `layout-xmake` uses xmake's words: `mingw` for Windows with the GNU ABI, `macosx`, `iphoneos`, `wasm`; `x64` on Windows with the MSVC ABI, `arm64`, and `arm64-v8a` on Android. The form is the other tool's; a file that tool writes beside its products (`deps/`, `.gens/`) has no counterpart.

`directory(...)` of each module returns the path for given facts, for a build program that places the products below it: `mcpp::place_products((mcpp::layout::cargo::directory(mcpp::target(), mcpp::host(), mcpp::profile()) + "/tools").c_str())`.

## Behaviour

The files are placed by the engine (mcpp SPEC-007, `place-products`), after a build that succeeded, as hard links where the file system has them. A build that fails changes none. A product no target makes any more is removed, as are the files of a layout the project no longer requests, and `mcpp clean` removes every placed file. Tests are not placed. Two packages of a workspace whose programs have one name are refused, naming both.

`build/` is outside `target/`: a project that uses `layout-xmake` adds it to its `.gitignore`.

Engine floor: 2026.12.28.1, the release that speaks protocol 23. Criterion: `.github/scripts/check-layout.sh`, on Linux, macOS and Windows.
