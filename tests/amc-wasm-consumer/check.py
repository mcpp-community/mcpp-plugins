#!/usr/bin/env python3
"""Feature-combination check for `mcpp.rules.amc` WASM TypeScript support.

    AMC=/path/to/staged/amc python3 tests/amc-wasm-consumer/check.py

With `rules-amc-wasm-ts` the TypeScript helper is generated, `xim:typescript`
adds a `tsc --noEmit --strict` check edge, and `xim:deno` is requested as the
V8 host runtime. The script also builds a copy with only `rules-amc` and
asserts the same projection emits the files without a TypeScript check action.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PLUGINS = HERE.parent.parent


def fail(message: str) -> int:
    print(f"error: {message}", file=sys.stderr)
    return 1


def root_ninja(root: Path) -> str:
    for path in sorted((root / "target").rglob("build.ninja")):
        if ".build-mcpp" not in path.parts:
            return path.read_text(encoding="utf-8", errors="replace")
    return ""


def build(root: Path) -> subprocess.CompletedProcess[str]:
    env = os.environ.copy()
    return subprocess.run(["mcpp", "build"], cwd=root, env=env, capture_output=True, text=True)


def main() -> int:
    if not os.environ.get("AMC"):
        return fail("set AMC to an amc executable with its providers installed beside it")
    shutil.rmtree(HERE / "target", ignore_errors=True)
    shutil.rmtree(HERE / ".mcpp", ignore_errors=True)

    print("== rules-amc-wasm-ts emits the helper and runs the TypeScript check")
    built = build(HERE)
    if built.returncode != 0:
        print(built.stdout + built.stderr, file=sys.stderr)
        return fail("the feature-enabled build failed")
    out = HERE / "target" / ".build-mcpp" / "out"
    contract = next(iter(sorted(out.rglob("*.wasmcontract.json"))), None)
    runtime = next(iter(sorted(out.rglob("amc_wasm.js"))), None)
    types = next(iter(sorted(out.rglob("amc_wasm.d.ts"))), None)
    stamp = next(iter(sorted(out.rglob("typescript.typecheck.stamp"))), None)
    if contract is None or runtime is None or types is None:
        return fail("the WASM projection did not write contract/d.ts/js files")
    if stamp is None:
        return fail("the TypeScript check edge did not produce its stamp")
    ninja = root_ninja(HERE)
    if "typescript" not in ninja or "typecheck" not in ninja:
        return fail("build.ninja does not name the TypeScript check edge")

    runner = shutil.which("node") or shutil.which("deno")
    if runner is not None:
        probe = runtime.parent / "smoke.mjs"
        probe.write_text(
            "const m = await import(new URL('./amc_wasm.js', import.meta.url));\n"
            "const bytes = new Uint8Array(4);\n"
            "new DataView(bytes.buffer).setInt32(0, 5, true);\n"
            "const api = m.createAmcWasm({ call(funcId, input) {\n"
            "  if (funcId !== 0) throw new m.AmcError(0n, 2);\n"
            "  const v = new DataView(input.buffer, input.byteOffset, input.byteLength);\n"
            "  const out = new Uint8Array(4);\n"
            "  new DataView(out.buffer).setInt32(0, v.getInt32(0, true) + v.getInt32(4, true), true);\n"
            "  return out;\n"
            "} });\n"
            "const r = api.wasm_add(2, 3);\n"
            "if (!r.ok || r.value !== 5) { console.error('wasm_add failed'); process.exit(1); }\n"
            "console.log('wasm js smoke: ok');\n",
            encoding="utf-8",
        )
        if runner.endswith("deno"):
            smoke = subprocess.run([runner, "run", "--allow-read", str(probe)], capture_output=True, text=True)
        else:
            smoke = subprocess.run([runner, str(probe)], capture_output=True, text=True)
        if smoke.returncode != 0 or "wasm js smoke: ok" not in smoke.stdout:
            print(smoke.stdout + smoke.stderr, file=sys.stderr)
            return fail("the generated JavaScript helper failed the V8 smoke")
        probe.unlink(missing_ok=True)
    else:
        print("  [SKIP] generated JS helper smoke (no node/deno on PATH)")

    print("== rules-amc alone emits the same projection without a TypeScript check")
    with tempfile.TemporaryDirectory(prefix="amc-wasm-off-") as temporary:
        copy = Path(temporary) / "project"
        shutil.copytree(HERE, copy, ignore=shutil.ignore_patterns("target", ".mcpp", "check.py"))
        manifest = copy / "mcpp.toml"
        text = manifest.read_text(encoding="utf-8").replace(
            'plugins = { path = "../..", features = ["rules-amc-wasm-ts"], host-module = true }',
            f'plugins = {{ path = "{PLUGINS.as_posix()}", features = ["rules-amc"], host-module = true }}',
        )
        manifest.write_text(text, encoding="utf-8")
        off = build(copy)
        if off.returncode != 0:
            print(off.stdout + off.stderr, file=sys.stderr)
            return fail("the feature-off build failed")
        out_off = copy / "target" / ".build-mcpp" / "out"
        if next(iter(sorted(out_off.rglob("amc_wasm.d.ts"))), None) is None:
            return fail("the feature-off projection did not write amc_wasm.d.ts")
        if next(iter(sorted(out_off.rglob("typescript.typecheck.stamp"))), None) is not None:
            return fail("the feature-off build ran a TypeScript check")
        ninja_off = root_ninja(copy)
        if "tsc" in ninja_off or "typecheck" in ninja_off:
            return fail("the feature-off graph names tsc")

    print("ok: mcpp.rules.amc WASM TypeScript features")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
