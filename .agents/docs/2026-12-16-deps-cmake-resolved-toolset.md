# `deps-cmake` keeps the subproject on mcpp's resolved C++ toolset

Date: 2026-12-16 (updated 2026-12-17 for 0.30.1)
Issue: `mcpp-community/mcpp-plugins#79`
Scope: `src/toolset.cppm`, `deps/cmake.cppm`, `src/testing.cppm`,
`tests/plugin-logic/`, `tests/cmake-graph-stdlib/`, `docs/40-deps.md`

## Problems

1. **Linux GCC row.** `mcpp.plugins.toolset::resolve` answered `detected` for
   the GCC payload because the driver alone is not complete: mcpp passes
   `--sysroot` and `-B <binutils>` itself. CMake therefore found the host C++
   compiler. On a host whose `c++` is clang/libc++, the subproject compiled
   with libc++ while the program linked libstdc++, failing with
   `undefined symbol: ... [abi:cxx11]`. Passing only `CMAKE_CXX_COMPILER` is
   not enough: CMake's compiler probe fails without the sysroot and binutils
   prefixes (`crt1.o`, `crti.o`, `-lm`).
2. **Clang with graph libstdc++.** With `gcc.libstdcxx` supplying the C++ ABI
   layer under an llvm toolchain, the plugin named `clang++` and Ninja but did
   not pass the graph's headers before the C library's headers, nor its
   `-nostdinc++`/`-stdlib=libstdc++`/runtime directory. The subproject built
   with clang's default libc++ and could not link into the libstdc++ program.

## Design

- `resolved_tools` gains `sysroot`, `binutils_dir`, `cxx_stdlib` and
  `cxx_abi_root`, read from the existing build-program accessors
  (`toolchain_sysroot`, `toolchain_binutils_dir`, `cxx_stdlib`, `cxx_abi_root`)
  in `detail::chain`. `resolve` keeps its `detected` answer on the Linux GCC row
  for `deps-vcpkg`; `resolve_named` turns that row into a `chain` for a foreign
  build system that can carry the prefixes.
- `deps-cmake` names the GCC row's compilers and archiver, and writes
  `<name>-toolchain.cmake` with `add_compile_options` and `add_link_options`
  for `--sysroot`/`-B`. Toolchain-file options reach CMake's compiler probes
  and targets and leave `CMAKE_*_FLAGS` from `cache_args` or the environment
  intact. The file is an action input, and the GCC chain is keyed like the
  other named toolsets.
- For a clang toolset with a graph-supplied libstdc++, `deps-cmake` uses the
  engine's contract toolchain (`${mcpp.contract}`). The contract's compile
  response file moves every `-isystem` pair under `MCPP_CXX_ABI_ROOT` ahead of
  the C library directories, which is required because libstdc++'s
  `<stdlib.h>` wrapper uses `#include_next`. The graph provider's runtime
  directories (found under the ABI root, e.g. `lib/` holding `libstdc++*`) are
  added to the link response file as `-L` and `-Wl,-rpath`. Contract builds are
  not kept in the installation cache.

## Follow-up: GCC payload-first mode (0.30.1)

A fresh mcpp home resolves the GCC payload in payload-first mode: the engine
compiles with `-isysroot <glibc>`, `-idirafter <glibc>/include`, `-B <binutils>`
and glibc `-B`/`-L`/`-rpath`/loader link flags, and `mcpp::toolchain_sysroot()`
is empty. The 0.30.0 toolchain file therefore carried only `-B`, and CMake's
compiler probe failed to link (`crt1.o`, `crti.o`, `-lm` missing) — found by
running the `llvm-libclang-cmake` consumer against a fresh test home.

`deps-cmake` now uses the engine contract for a GCC row whose
`toolchain_sysroot()` is empty (0.30.1): the contract carries the complete
payload-first target side (`-isysroot`, `-idirafter`, kernel includes, `-B`,
link directories, loader and clean specs), and the same contract reader sets
CMake's compilers and archiver. The sysroot-mode row keeps the cached
toolchain file from 0.30.0. Contract builds stay out of the installation
cache.

Measured locally in a fresh home with gcc@16.2.0 and the payload-first flags:
`tests/cmake-consumer` (C + CMake shared library) configured, linked and ran;
the `llvm-libclang-cmake` consumer built and its test passed. `plugin-logic`
covers both sysroot-mode and payload-first rows.

## Measurements

- GCC payload: a CMake C+C++ library configures and links with xim gcc 16.1.0
  using the generated toolchain file; user `CFLAGS`/`CMAKE_CXX_FLAGS` survive.
- Clang 22.1.8 + `gcc.libstdcxx` 16.1.0.1 on Linux x86_64: the static C++
  subproject built, linked into the mcpp program, and ran; the installed
  artifact's `DT_NEEDED` is `libstdc++.so.6`, with no libc++ and RUNPATH/handoff
  through the graph runtime directory.
- `cmake-consumer` (GCC row), `cmake-cache`, `cmake-cross` (musl contract) and
  `plugin-logic` pass locally; the new `cmake-graph-stdlib` CI fixture runs the
  graph libstdc++ path on the Linux `consumers` lane.

## Not done

- Native Windows/macOS probes are left to CI. Windows/macOS named clang rows
  keep their previous path; the GCC prefix toolchain file is generated only
  for GCC toolsets.
- The contract's profile flags (`-O*`, `-g*`) retain the existing cross-contract
  behaviour; changing that ordering is outside this fix.
