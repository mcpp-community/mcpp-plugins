# `rules-python`

`mcpp.rules.python` binds a C++23 module's surface to Python from one declaration in `build.mcpp`.
The module itself is untouched: no Python header, no marker macro, no
visibility attribute, and no `#include` in the source a C++ consumer imports.
Module `mcpp.rules.python`; engine floor 2026.10.30.1; from 0.28.0.

Two backends share the same declaration:

- **`binding::nanobind`** builds a native CPython extension over
  `mcpplibs.mwrap.nanobind`. The rule writes the one translation unit
  `NB_MODULE` lives in, adds the Python SDK's include directory, and copies the
  linked shared library to `<module><EXT_SUFFIX>` in a staging directory.
- **`binding::ctypes`** builds the zero-Python-build-dependency path: an
  `extern "C"` glue translation unit plus a `ctypes` wrapper with type hints.
  No `Python.h`, no `uv` and no nanobind are needed at build time.

## Use

The module is an ordinary C++23 module:

```cpp
export module fast_ops;
import std;

export namespace fast_ops {
inline int add(int a, int b) { return a + b; }
inline std::string greet(std::string_view name) {
    return "Hello, " + std::string(name) + "!";
}
}
```

### Native extension (`binding::nanobind`)

```toml
[dependencies]
mcpplibs.mwrap.nanobind = "3.1.0"

[build-dependencies]
mcpp.plugins = { version = "0.28.0", features = ["rules-python"] }

# The SDK the project builds against. `rules-python` reads the payload and never
# requests one; a nanobind-m release with the `python-sdk` feature supplies the
# same default.
[xlings.workspace]
"xim:python" = "3.13.12"

[build]
sources = ["src/*.cppm"]

[targets.fast_ops]
kind = "shared"
```

```cpp
// build.mcpp
import std;
import mcpp;
import mcpp.rules.python;

namespace py = mcpp::rules::python;

int main() {
    py::options opt;
    opt.mode          = py::binding::nanobind;
    opt.surface       = py::discovery::explicit_list;
    opt.module_name   = "fast_ops";
    opt.cpp_module    = "fast_ops";
    opt.cpp_namespace = "fast_ops";
    opt.exports = {
        { "add", "", "Add two integers.", { "a", "b" } },
        { "greet", "", "Greet a name (UTF-8).", { "name" } },
    };
    return py::emit(opt).ok ? 0 : 1;
}
```

`emit` adds the generated entry to the build graph, adds the Python SDK's
include directory, emits the link rules for the host, and submits an
`role = "artifact"` action that copies the linked file to
`<stage_dir>/<module><EXT_SUFFIX>` with the engine's own
`${mcpp.self} stage --output`. No Python interpreter, shell or extra build
tool is involved, so headers-only cross compilation needs no host Python.

### Reflected surface (`discovery::reflect`, GCC 16)

```cpp
py::options opt;
opt.mode        = py::binding::nanobind;
opt.surface     = py::discovery::reflect;   // no export list
opt.module_name = "fast_ops";
opt.cpp_module  = "fast_ops";
return py::emit(opt).ok ? 0 : 1;
```

The generated entry walks `std::meta::members_of(^^<cpp_namespace>, ...)` and
binds every exported free function. `cpp_namespace` defaults to the final
segment of `cpp_module`. This path emits `-std=c++26 -freflection` and requires
GCC 16 or newer; another compiler, including GCC 15, is refused with a warning.
The surface is explicit: this M1 slice does not probe a compiler for reflection
support automatically.

### ctypes backend

```toml
[build-dependencies]
mcpp.plugins = { version = "0.28.0", features = ["rules-python"] }

[targets.mathlib]
kind = "shared"
```

```cpp
py::options opt;
opt.mode         = py::binding::ctypes;
opt.python_env   = py::env::none;
opt.module_name  = "mathlib";
opt.cpp_module   = "mathlib";
opt.cpp_namespace = "mathlib";
opt.functions = {
    { "add", "", { { "a", py::type_kind::i32 }, { "b", py::type_kind::i32 } },
      py::type_kind::i32, "Return the sum." },
};
return py::emit(opt).ok ? 0 : 1;
```

The generated `.py` loads the project's own shared library beside itself, so
the C++ consumer in the same project links exactly the artifact Python loads.
It searches the wrapper's own directory and every directory between it and the
artifact, so `deploy_to = "pkg/sub"` still finds `lib<library>.so` /
`<library>.dll` at the artifact root.

## Options

| field | default | meaning |
|---|---|---|
| `module_name` | required | Python module name; also the generated file's stem |
| `cpp_module` | required for ctypes, explicit_list and reflect | the C++23 module the entry imports |
| `cpp_namespace` | final segment of `cpp_module` for reflect; empty otherwise | namespace exports are resolved in |
| `target_name` | `module_name` | shared-library target for `${mcpp.target_file:<name>}` |
| `library_name` | `module_name` | ctypes library base name |
| `symbol_prefix` | `mcpp_py_<module_name>_` | ctypes C symbol prefix |
| `out_dir` | `mcpp::out_dir() + "/python"` | generated source and wrapper directory |
| `stage_dir` | `out_dir + "/pkg"` | native extension and `.pyi` staging directory |
| `deploy_to` | `"."` | placement relative to the artifact |
| `mode` | `binding::nanobind` | `nanobind` or `ctypes` |
| `python_env` | `env::auto_` | `auto_`, `uv`, `xim`, `host`, `none` |
| `surface` | `discovery::auto_` | `auto_`, `explicit_list`, `reflect`, `manual` |
| `python` | empty | explicit interpreter (`tool::choice`); a failed choice is not replaced by another source |
| `uv` | empty | explicit uv program (`tool::choice`) |
| `python_include_dir` | empty | override `<Python.h>` directory |
| `python_library_dir` | empty | override the Windows `libs/` directory |
| `python_library` | empty | override the Windows import library |
| `ext_suffix` | empty | override the interpreter's `EXT_SUFFIX` |
| `manual_entry` | empty | project-written NB_MODULE translation unit |
| `functions` | empty | ctypes declarations |
| `exports` | empty | nanobind explicit export declarations |
| `import_stl` | `true` | import `mcpplibs.mwrap.nanobind.stl` in the entry |
| `emit_stub` | `true` | write `<module>.pyi` for explicit exports |
| `register_with_build` | `true` | false writes files and leaves the graph alone |

`export_decl` is `{ name, cpp_expr, doc, arg_names }`. An empty `cpp_expr`
means `cpp_namespace::name`, or `name` when there is no namespace.
`function_decl` is `{ name, cpp_expr, params, ret, doc }`. `discovery::manual`
compiles `manual_entry` directly and generates no entry file of its own.

## Python SDK discovery

`binding::nanobind` takes the SDK from the first level that answers, in this
order. A level that answers is final; the levels below it are not consulted.
(`binding::ctypes` needs none of this and states `env::none`.)

1. **Explicit `build.mcpp` options — strict, never replaced.**
   - `python_include_dir` **and** `ext_suffix` together are headers-only cross
     compilation: no interpreter runs, and `python_library_dir` /
     `python_library` are applied as stated (with their environment fallbacks
     only when the option is empty).
   - Otherwise `options::python` — a program path, `tool::program(...)` or
     `tool::root(...)` — is resolved once through the tool model and probed. A
     choice that fails, or is not a Python SDK, refuses with a warning; it is
     **never** replaced by a lower level.
2. **Shared environment and virtual environment** (`python_env != env::none`):
   - `MCPP_PYTHON_INCLUDE_DIR` + `MCPP_PYTHON_EXT_SUFFIX`: the headers-only
     pair; no interpreter runs.
   - `MCPP_PYTHON_EXECUTABLE`: strict and probed once. If it is set and is not
     a Python SDK, the build is refused rather than falling through to
     `xim:python`, `uv` or `PATH`.
   - `VIRTUAL_ENV`: its `bin/python3`, `bin/python`,
     `Scripts/python.exe` or `python.exe` is probed before the graph's payload.
3. **Graph `xim:python`** (`env::auto_` or `env::xim`): the payload the project
   declared — `[xlings.workspace] "xim:python" = "3.13.12"`, as above — or the
   one a build-dependency's `python-sdk` feature declares.
   `rules-python` reads `mcpp::xpkg_dir("xim", "python")`; it never requests the
   payload, so a build that names its own SDK downloads nothing for this rule.
4. **`uv` and the host `PATH`** (`env::auto_`, `env::uv`, `env::host`):
   `uv python find` through `options::uv` -> `MCPP_UV` -> `PATH`, then
   `python3`/`python` on `PATH`.

Partial environment overrides (`MCPP_PYTHON_INCLUDE_DIR`,
`MCPP_PYTHON_LIBRARY_DIR`, `MCPP_PYTHON_LIBRARY`, `MCPP_PYTHON_EXT_SUFFIX`) are
applied after a probe, so an interpreter's `sysconfig` can never overwrite a
stated value.

### One SDK for the whole extension

`mcpplibs.mwrap.nanobind` compiles `nb_runtime.cpp` in its own build program,
where the extension's `build.mcpp` options do not reach. Its `python-sdk`
feature (`default = ["runtime", "python-sdk"]`; 3.1.0 states the same version
under `[xlings.workspace]`) provisions `xim:python` 3.13.12, so the extension
and the runtime share one SDK when the extension also takes `xim:python`
(level 3) or the shared environment (level 2). Declaring the payload in the
consumer's own `[xlings.workspace]` is also what makes it visible to the
extension's build program. When `rules-python` selects a consumer-local SDK
(level 1, `uv` or the host) while the graph also installed `xim:python`, it
prints an actionable `mcpp::warning`: the two halves would be built against
different headers. To choose your own SDK, share it with the dependency:

- set `MCPP_PYTHON_EXECUTABLE`, `VIRTUAL_ENV` or `MCPP_PYTHON_INCLUDE_DIR` —
  the environment both build programs read — or
- declare `[xlings.workspace] "xim:python" = "3.13.12"` in the consumer, or
- disable the dependency's default SDK:

  ```toml
  [dependencies]
  mcpplibs.mwrap.nanobind = { version = "3.1.0", default-features = false, features = ["runtime"] }
  ```

The interpreter that answers is asked once for `sysconfig.get_path('include')`,
`sysconfig.get_path('platinclude')`, `EXT_SUFFIX`, `LIBDIR`, the Python library
name and its major/minor version. The answers are recorded as
`python.executable`, `python.include` and `python.ext_suffix` facts. Debian and
Ubuntu keep `Python.h` and its architecture-specific companions in different
directories; when `platinclude` differs from `include`, the rule adds both.

On Linux and macOS the extension does not link `libpython`: a CPython
extension resolves the interpreter's symbols from the process that loaded it.
macOS adds `-undefined dynamic_lookup`. Windows links the exact versioned
import library (`python313`, never `python3.lib` or `python313_d.lib`) and
refuses a static CRT, which cannot be mixed with the interpreter's dynamic CRT.
That refusal is checked before anything is written or registered, so a refused
build leaves no side effect.

## Limits

- `include_dir`, `cxxflag` and the `link_*` directives are package-wide in the
  engine today. A `binding::nanobind` (or `discovery::reflect`) package is
  therefore assumed to own a single shared-library extension target; the
  artifact copy also leaves the original linked shared library in `target/`.
- `reflect` is a GCC 16 or newer path and is explicit: this M1 slice does not
  probe a compiler for reflection support automatically. Clang and MSVC users
  state `explicit_list` or `manual`.
- An overloaded C++ function needs an explicit `cpp_expr` (for example a cast)
  in `explicit_list`; reflection binds each non-overloaded exported function.
- The `ctypes` backend carries only the value types in `type_kind`. Classes,
  keyword arguments and zero-copy buffers belong to the nanobind backend.
- The `ctypes` bridge catches C++ exceptions at the `extern "C"` boundary and
  returns the zero/empty sentinel (`0`, `false` or `""`). A caller that needs
  rich Python exception translation uses `binding::nanobind`.
- `register_with_build = false` writes the entry, the stub and the wrapper and
  changes nothing else: no `cxxflag`, no `rerun_if_env_changed`, no link input,
  no artifact action and no deployment. A headers-only `emit` with that setting
  runs no interpreter and leaves `python_executable` empty.
- A reflected export list is discovered from the exported namespace only;
  unexported helpers are not bound.

## Criteria

- `tests/all-rules-compile` compiles the package and calls every pure renderer
  and both answers of `validate` on GCC and LLVM. It also asserts the
  `_mcpp_res` bridge local, the `deploy_to` parent search, an overloaded
  `cpp_expr` without a doubled `&`, the `.pyi` content, and a headers-only
  `emit` with `register_with_build = false` (no interpreter run).
- `tests/python-consumer` builds the `ctypes` backend with `env::none`, runs
  the unchanged C++ consumer, imports the generated wrapper from a real
  Python process, and asserts the exception sentinel.
- `tests/python-nanobind-consumer` builds a native `.cpython-*.so` and `.pyi`
  from an explicit export list and asserts the bound surface.
- `tests/python-reflect-consumer` builds the same surface with no export list
  on GCC 16 and asserts the reflected bindings.
- A CI step runs `tests/all-rules-compile` with `MCPP_NO_AUTO_INSTALL=1` and a
  fake headers pair, asserting that an explicit interpreter is not replaced by
  the shared environment.
