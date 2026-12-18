# `dist-deb` and `dist-rpm` package a library in the distribution's layout

Date: 2026-12-19 (0.31.0)
Issue: `mcpp-community/mcpp-plugins#78`
Scope: `dist/linux-package.cppm`, `src/plugins.cppm` (`package::info::kind`,
`deps`), `tests/plugin-logic/`, `tests/library-package-consumer/`,
`docs/30-dist.md`

Engine: mcpp 2026.12.18.1 (mcpp#1097 hands a library's staged tree to a format
a package provides). The package floor stays 2026.10.30.1; a program needs
nothing newer.

## Design

- The layout is chosen from the staged `mcpp-package.json` (`kind` or `mode` is
  `library`), not from an option, so one build program packs both kinds.
- The engine's `files` roles drive placement (`interface`, `library`,
  `metadata`, each with its `leg`). Symlinks are not in `files` (engine
  `describe`), so the tree is walked for them and they take the same path
  rules. Anything unlisted, unplaceable or colliding is refused by name rather
  than placed by a guess.
- `.pc` and `.cps` are rewritten to the installed directory. The engine's text
  (`prefix=${pcfiledir}/../../..`, `libdir=${prefix}/lib/<leg>`,
  `@prefix@/lib/<leg>`) is a contract the package checks and refuses to
  install without.
- Package architecture, file name and multiarch directory all come from the
  staged leg.

## Measured, and decided from it

1. **The engine's `gcc-runtime` bound is not a symbol requirement.** The
   fixture's `libmathkit.so`, built by GCC 16.2, carries
   `xim:gcc-runtime@>=16` (the builder's GCC major, `library_pipeline.cppm`),
   but `objdump -T` shows it references only `GLIBCXX_3.4` and
   `GLIBCXX_3.4.32` (libstdc++ of GCC 13.2). Linked against a GCC 14 libstdc++
   (`libstdc++.so.6.0.33`) it ran and printed the expected value. Translating the
   bound to `libstdc++6 (>= 16)`, as the pull request's first revision did,
   gave the default package `Depends: libc6 (>= 2.2.5), libstdc++6 (>= 16)`,
   which a system whose libstdc++6 is GCC 14's (Debian 13, Ubuntu 24.04) cannot
   satisfy although the library runs there. The fixture hid it by overriding the
   entry in `options::depends`.
   **Decision:** the C++ runtime is named without a version
   (`libstdc++6`, `libstdc++`); a project that knows its need states it in
   `options::depends`, which replaces the automatic entry. The fixture no longer
   overrides it, so CI checks the default. glibc keeps its bound: the engine
   takes it from the highest `GLIBC_*` version the library references, which is
   what `libc6 (>= X)` states.
2. **Debian's multiarch tuple is not the architecture name.**
   `dpkg-architecture -appc64el -qDEB_HOST_MULTIARCH` is
   `powerpc64le-linux-gnu`; the first revision mapped it to `ppc64el-linux-gnu`,
   a directory the loader does not search. Only `i686` (to `i386`) and `arm`
   need a translation; the others agree with the leg's triple. Checked for
   `i386`, `armhf`, `armel`, `arm64`, `amd64`, `riscv64`, `s390x`, `loong64`.
3. **The program package is unchanged.** `tests/linux-package-consumer` packed
   on `main` and on the branch (mcpp 2026.12.18.1, `SOURCE_DATE_EPOCH` set)
   gives byte-identical deb and rpm.
4. **Re-staging gives the same bytes** for the library deb and rpm, with the
   engine's relocation and strip steps in between.

## Refuted

- **Making a shared library 0644 in a deb** on the ground that Debian policy
  forbids an executable library. Policy 10.2 says only that a shared object that
  is *not* a public library "must not be installed executable"; it states no
  rule for a public one. Left at the mode the linker wrote (0755), which is
  also what an rpm wants.

## Not translated

- The `Requires.private` lines the engine writes into a `.pc` name the
  library's mcpp dependencies by the engine's spelling; no distribution package
  carries those names. `docs/30-dist.md` says so, and a library with mcpp
  dependencies states what a consumer needs in `options::depends`.
- No `ldconfig` scriptlet or trigger is written. Both distributions search
  `/usr/lib/<multiarch>` and `/usr/lib64` by default, and the fixture's C
  consumer links and runs from the installed deb without one.
