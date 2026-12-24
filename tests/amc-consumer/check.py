#!/usr/bin/env python3
"""End-to-end check for `mcpp.rules.amc`.

    AMC=/path/to/staged/amc python3 tests/amc-consumer/check.py

`AMC` names an `amc` executable whose providers sit beside it (or set
`AMC_PROVIDERS_FILE`). The script also exercises the manual PATH fallback when
the AMC directory is available.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
GENERATED = (
    "amc_generated.hpp",
    "amc_abi_check.hpp",
    "amc_generated.rs",
    "amc_generated.zig",
    "amc_lua_contract.hpp",
)


def fail(message: str) -> int:
    print(f"error: {message}", file=sys.stderr)
    return 1


def build(env: dict[str, str] | None = None, *, use_amc: bool = True) -> subprocess.CompletedProcess[str]:
    merged = os.environ.copy()
    if use_amc:
        amc = merged.get("AMC", "")
        if not amc:
            return subprocess.CompletedProcess(["mcpp", "build"], 2, "", "AMC is not set")
        merged["AMC"] = amc
    else:
        merged.pop("AMC", None)
    if env:
        merged.update(env)
    return subprocess.run(["mcpp", "build"], cwd=HERE, env=merged, capture_output=True, text=True)


def find_one(root: Path, pattern: str) -> Path | None:
    return next(iter(sorted(root.rglob(pattern))), None)


def main() -> int:
    amc = os.environ.get("AMC", "")
    if not amc:
        return fail("set AMC to an amc executable with its providers installed beside it")
    amc_path = Path(amc).resolve()

    shutil.rmtree(HERE / "target", ignore_errors=True)
    shutil.rmtree(HERE / ".mcpp", ignore_errors=True)

    print("== first build through $AMC")
    first = build()
    if first.returncode != 0:
        print(first.stdout + first.stderr, file=sys.stderr)
        return fail("the first build failed")
    if "Using amc (mcpp.rules.amc)" not in first.stdout + first.stderr:
        return fail("the build did not report the mcpp.rules.amc tool decision")

    out = HERE / "target" / ".build-mcpp" / "out"
    artifact = find_one(out, "amc-consumer.abix")
    if artifact is None or not artifact.is_file():
        return fail("no amc-consumer.abix artifact under target/.build-mcpp/out")
    for generated in GENERATED:
        if find_one(out, generated) is None:
            return fail(f"missing projection: {generated}")
    if find_one(out, "amc_generated.cppm") is None:
        return fail("missing C++ module projection: amc_generated.cppm")
    if find_one(out, "metadata.abixmeta") is None:
        return fail("missing metadata edge output: metadata.abixmeta")

    print("== the program still builds and runs")
    app = next((p for p in (HERE / "target").rglob("bin/app") if p.is_file() and os.access(p, os.X_OK)), None)
    if app is None:
        return fail("no bin/app under target/")
    subprocess.run([str(app)], check=True)

    print("== a transitive header re-runs amc build")
    before = artifact.stat().st_mtime
    time.sleep(1)
    (HERE / "include" / "amc_demo_detail.hpp").touch()
    if build().returncode != 0:
        return fail("the build after a transitive header change failed")
    if not (artifact.stat().st_mtime > before):
        return fail("amc build did not re-run after a transitive header changed")

    print("== amc verify accepts the frozen contract")
    contract = HERE / "target" / "amc_demo.contract.abix"
    shutil.copy2(artifact, contract)
    if build({"AMC_DEMO_CONTRACT": str(contract)}).returncode != 0:
        return fail("amc verify rejected the frozen contract")

    print("== amc verify rejects a drifted layout")
    header = HERE / "include" / "amc_demo_detail.hpp"
    saved = contract.with_name(contract.name + ".detail")
    shutil.copy2(header, saved)
    header.write_text(
        header.read_text(encoding="utf-8").replace(
            "using step_type = std::int32_t;", "using step_type = std::int64_t;"
        ),
        encoding="utf-8",
    )
    drifted = build({"AMC_DEMO_CONTRACT": str(contract)})
    if drifted.returncode == 0:
        return fail("amc verify accepted a drifted layout")
    if "drift" not in drifted.stdout + drifted.stderr:
        print(drifted.stdout + drifted.stderr, file=sys.stderr)
        return fail("the build failed, but not because amc verify reported drift")
    shutil.copy2(saved, header)
    saved.unlink(missing_ok=True)
    contract.unlink(missing_ok=True)

    print("== an unchanged build is a no-op")
    before = artifact.stat().st_mtime
    if build().returncode != 0:
        return fail("the unchanged build failed")
    if artifact.stat().st_mtime != before:
        return fail("the unchanged build re-ran amc build")

    print("== manual PATH fallback resolves the tool")
    shutil.rmtree(HERE / "target", ignore_errors=True)
    env = {"PATH": str(amc_path.parent) + os.pathsep + os.environ.get("PATH", "")}
    path_build = build(env, use_amc=False)
    if path_build.returncode != 0:
        print(path_build.stdout + path_build.stderr, file=sys.stderr)
        return fail("the manual PATH build failed")
    text = path_build.stdout + path_build.stderr
    if "Using amc (mcpp.rules.amc)" not in text:
        return fail("the PATH build did not report the mcpp.rules.amc tool decision")

    print("ok: mcpp.rules.amc")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
