# `rules-amc`

`mcpp.rules.amc` puts the AMC interface compiler on the `mcpp build` path. It
turns a claimed interface surface — a public header, a `.cppm` interface module
or a full `.abic.toml` manifest — into `.abix` contracts and declared projection
edges for C++ (header and module), Rust, Zig, Lua and WASM, with optional
`amc verify` and `amc metadata` checks. Module `mcpp.rules.amc`; from 0.31.0.

The rule claims no file extension and names no `rule_module`: the surface and
the projections are stated by the consumer's `build.mcpp`. AMC runs as the
`xim:amc` payload (`amc`, its providers and `amc-providers.toml` in one tree),
requested when no explicit tool, `$AMC` or manual `amc` on `PATH` answers.

## Use

```toml
# mcpp.toml
[build-dependencies.mcpp]
plugins = { version = "0.31.0", features = ["rules-amc"] }
```

```cpp
// build.mcpp
import std;
import mcpp;
import mcpp.rules.amc;

int main() {
    mcpp::rules::amc::options o;
    o.input.files        = {"include/math_api.hpp"};   // or {"src/api.cppm"}
    o.input.symbols      = {"math::add", "math::Point"};
    o.input.include_dirs = {"include"};
    o.projections        = {
        {.language = "cpp"},
        {.language = "rust"},
        {.language = "zig"},
        {.language = "lua"},
    };
    return mcpp::rules::amc::configure(o) ? 0 : 1;
}
```

Three shapes are available, each a composition of the one below it:
`configure(options)` plans and submits; `make_plan(options, error)` returns the
edges as data for a caller that edits them; `submit(plan)` submits the edges as
`mcpp::action`s. `make_plan` writes nothing and reads only declared inputs.

Managed mode derives the manifest and emits it through `${mcpp.self} write`, so
planning never constructs a file while `build.mcpp` runs. Full-manifest mode
uses an authored `.abic.toml` (`o.manifest = "..."`) and reads only
`[[import]].files`, `[[import]].flags` and `[[export]].output` to name the
graph nodes.

### C++ modules

A `.cppm` input works in managed and full-manifest mode. Exported declarations
are selectable; a requested non-exported symbol fails. Re-exported surfaces and
module partitions are read when the imported module or partition BMI is
available to Clang through `-fmodule-file=<module>=<bmi>` in `input.flags` or
the compile database (for example `-fmodule-file=pkg:part=part.pcm`).

The C++ projection writes `amc_generated.hpp`, `amc_abi_check.hpp` and
`amc_generated.cppm`. Set `expose_module = true` on a C++ `projection` to add
the generated module interface to the graph as
`skl.amc.generated.<package>` with `action.provides`; a consumer can then
`import` it directly. That consumer sets `modules = true` and depends on the
ABIX packages the projection re-exports. Declare the projection's imports
exactly in `projection.module_imports`: the default is
`skl.abix.model`, `skl.abix.metadata` and `skl.abix.runtime`; add
`skl.abix.std` for strings/spans, or `skl.abix.interface` and `skl.mics` for
interfaces.

```cpp
o.projections = {{.language = "cpp", .expose_module = true}};
```

### WASM JavaScript and TypeScript

A `{"language": "wasm"}` projection derives its outputs from the projection
arguments: `<artifact-stem>.wasmcontract.json`, the runtime-agnostic bridge
under `bridge/`, and the selected guest SDKs under `guest/` (`--wasm-guest
rust|c|assemblyscript|typescript|all`; empty defaults to `rust`). The
TypeScript/JavaScript guest is a host-side ESM codec plus `.d.ts` declarations.

The feature combination is explicit:

| features | payloads installed on request | what it adds |
|---|---|---|
| `rules-amc` | `xim:amc` | AMC and WASM generation with no JS/TS runtime or compiler |
| `rules-amc-wasm-js` | `xim:amc`, `xim:deno` | V8 runtime (`deno`) for the generated JavaScript/TypeScript helper |
| `rules-amc-wasm-ts` (implies `rules-amc-wasm-js`) | `xim:amc`, `xim:deno`, `xim:typescript` | native `tsc` 7 and a `role = "check"` action running `tsc --noEmit --strict` on `amc_wasm.d.ts` |

Payloads are declared `provision = "on-request"` and requested only when a
build program emits a `--wasm-guest typescript` projection; enabling a feature
without such a projection downloads nothing. Set `typecheck_typescript = false`
on the projection to turn the declaration check off, and use
`options::typescript` to name an explicit `tsc` program (a failed explicit
choice is never replaced).

QuickJS-ng 0.18 was tested against the generated helper and lacks the
`TextEncoder` the codec creates at module load, so V8 is the supported runtime
for this path; the `xim:deno` payload is the default V8 host and Node/Deno also
work when installed manually.

### Verification, metadata and deployment

`o.verify = "contract.abix"` adds a `role = "check"` edge running
`amc verify <contract> <implementation>`. `o.verify_artifact` selects which
planned artifact is checked (by path or file name); empty selects the first.
`o.verify_blocking = true` gates compilation on the check; otherwise the check
runs parallel and drift still fails the build.

`o.metadata = true` adds `amc metadata <artifact> -o <output>` and names the
`.abixmeta` region as an edge output. `o.metadata_artifact` selects the source
artifact and `o.metadata_output` overrides the default path.

`projection::deploy_to` places a projection's files beside the program through
`mcpp::deploy`; an empty value leaves them under the output directory.

## Options

| field | default | meaning |
|---|---|---|
| `tool` | `xim:amc` payload | explicit `amc` program (`tool::choice`); a failed choice is never replaced |
| `typescript` | `xim:typescript` payload | explicit `tsc` program (`tool::choice`) for the WASM TypeScript check |
| `providers` | beside the tool | `AMC_PROVIDERS_FILE` passed to every action |
| `environment` | empty | extra environment pairs for every action |
| `manifest` | empty | authored `.abic.toml`; empty selects managed mode |
| `input.language` | `"cpp"` | variable `language` in the managed import |
| `input.files` | required in managed mode | interface files (headers or module interfaces) |
| `input.symbols` | required in managed mode | contract symbols; a missing name fails |
| `input.flags` | empty | AMC frontend flags |
| `input.include_dirs` | empty | appended as `-I` |
| `input.standard` | `"c++23"` | adds `-std=<value>` when `input.flags` has none |
| `input.triple` | `mcpp::target()` | managed manifest target triple |
| `package_name` / `package_version` | package manifest | managed `[package]` values |
| `artifact` | `<package>.abix` | managed `[[export]].output` |
| `build_dir` | `<out>/abix` | `amc build -B` directory |
| `cache` / `cache_dir` | `true` / `<out>/amc-cache` | AMC instantiation cache |
| `artifacts` | manifest exports or `artifact` | explicit artifact outputs |
| `inputs` | empty | extra files watched by the build edge |
| `dependencies` | empty | `amc build --deps` files |
| `args` | empty | extra `amc build` arguments |
| `projections` | empty | `{ language, artifact, directory, args, outputs, expose_module, module_name, module_imports, deploy_to, typecheck_typescript }` |
| `projection_dir` | `<out>/amc` | base directory for derived projections |
| `verify` / `verify_artifact` | empty | frozen contract and the artifact it verifies |
| `verify_args` | empty | extra `amc verify` arguments |
| `verify_blocking` | `false` | gate compilation on the check |
| `metadata` / `metadata_artifact` / `metadata_output` / `metadata_args` | `false` / first / derived / empty | optional `amc metadata` edge |
| `scan_includes` | `true` | watch transitive headers the interface files include |
| `scan_modules` | `true` | watch imported `.cppm`/`.ixx`/`.cxxm` sources |

Projection output names are known before the action runs: C++ writes
`amc_generated.hpp`, `amc_abi_check.hpp` (and `amc_generated.cppm` when
`expose_module`), Rust `amc_generated.rs`, Zig `amc_generated.zig`,
`amc_signature_check.zig`, `build.zig`, `build.zig.zon`, and Lua
`amc_lua_contract.hpp` (or `amc_lua_ffi.lua` with `--lua-ffi`). Any other
language or output layout uses `projection::outputs`.

## Tool sources and manual installation

The official source is `xim:amc`, declared by `[feature-xlings.rules-amc]` with
`provision = "on-request"` and requested through `mcpp.plugins.tool`. A build
resolves the tool in this order:

1. `options::tool` when the build program names a program;
2. `$AMC`;
3. an engine override (`[xlings.overrides] "xim:amc" = "..."` or
   `MCPP_XLINGS_OVERRIDE_XIM_AMC`);
4. an installed `xim:amc` payload;
5. a manual `amc` executable on `PATH`;
6. the `xim:amc` payload asked for on request.

A manual installation keeps `amc`, its `amc-<language>` providers and
`amc-providers.toml` in the same directory. Unpack an AMC release tarball or use
a local build, then set `AMC=/path/to/amc` or add that directory to `PATH`, or
name the driver in `options::tool`. Set `AMC_PROVIDERS_FILE` or
`options::providers` when the provider manifest is not beside the driver. The
source, destination and decisions are recorded with `mcpp::decision`/`mcpp::fact`
(`amc.tool`, `amc.tool.source`, `amc.version`, `mcpp.plugins`).

## Limits

- `amc build` currently has no depfile flag. Transitive header and `.cppm`
  imports are found conservatively by source scanning; a generated or
  conditional include may be named explicitly in `options::inputs`, and
  `scan_includes = false` / `scan_modules = false` leave that to the caller.
- Managed mode's `symbols` list is a contract and is not auto-discovered.
  Malformed manifests belong to AMC; the rule reads only the fields that name
  graph nodes.
- A generated C++ module's action `imports` list must match the compiler's
  scan. The rule cannot know whether a manifest uses strings/spans or
  interfaces before the artifact exists, so those extra modules are stated in
  `projection.module_imports`.
- The default `amc` output directory is under `mcpp::out_dir()`; deployments
  happen only where `projection::deploy_to` is set.
- The `verify` check covers the selected artifact; multiple exports are
  verified by separate plans or by calling `amc verify` directly. `verify_args`
  passes extra flags such as `--wasm-contract`.
- Changing a path dependency's plugin source does not trigger consumer
  recompilation; use a clean build during development.
- Windows and macOS hosts resolve the same tool and provider layout, but
  end-to-end CI coverage waits on the `xim:amc` payload for those platforms.

## Criteria

`tests/amc-consumer` builds header input with C++, Rust, Zig and Lua
projections, metadata extraction, verify acceptance and drift, a transitive
header rebuild, a no-op rebuild, and the manual `PATH` fallback. Run it with

```bash
AMC=/path/to/amc python3 tests/amc-consumer/check.py
```

`tests/amc-module-consumer` uses a `.cppm` interface input and imports the
generated `skl.amc.generated.<package>` module from a C++23 consumer.

`tests/amc-wasm-consumer` enables `rules-amc-wasm-ts`, emits the TypeScript
guest with `--wasm-guest typescript`, and asserts the generated declarations
pass the `tsc --noEmit --strict` check edge; without the feature the same
projection generates files and installs no runtime or compiler.
