#!/usr/bin/env bash
# Import the native extension a rules-python fixture built and run its verifier.
#
# usage: verify-python-extension.sh <fixture-dir>
#
# The interpreter MUST be the one the rule built against: Ubuntu's python3 is
# too old for a cpython-313 extension. The rule records it as a
# `python.executable` fact, which is the first answer. The payload glob is a
# fallback for a cold build-program cache and names no version, so a future
# xim:python release does not require editing this script.
set -eu

repo=$(cd "$(dirname "$0")/../.." && pwd)
fixture=${1:?usage: verify-python-extension.sh <fixture-dir>}
case "$fixture" in
  /*) ;;
  *) fixture="$repo/$fixture" ;;
esac
cd "$fixture"

py=
if [ -f target/.build-mcpp/build.mcpp.cache ]; then
  py=$(sed -n 's/^d fact python\.executable=//p' target/.build-mcpp/build.mcpp.cache \
       | tr -d '\r' | head -1)
fi
if [ -z "$py" ]; then
  for root in "${XLINGS_HOME:-}" "${MCPP_HOME:-}" "$HOME/.xlings" "$HOME/.mcpp"; do
    [ -n "$root" ] || continue
    for cand in \
      "$root"/registry/data/xpkgs/xim-x-python/*/bin/python3 \
      "$root"/registry/data/xpkgs/xim-x-python/*/python.exe \
      "$root"/data/xpkgs/xim-x-python/*/bin/python3 \
      "$root"/data/xpkgs/xim-x-python/*/python.exe; do
      if [ -f "$cand" ]; then py=$cand; break 2; fi
    done
  done
fi
py=${py:-${MCPP_PYTHON_EXECUTABLE:-$(command -v python3 || command -v python || true)}}
test -n "$py" || { echo "FAIL: no Python interpreter to run verify.py"; exit 1; }
if command -v cygpath >/dev/null 2>&1; then
  py=$(cygpath -u "$py")
fi

echo "python: $("$py" -c 'import sys; print(sys.version.split()[0], sys.executable)')"
ext=$(find target \( -name 'fast_ops.cpython-*.so' -o -name 'fast_ops.cp*.pyd' \) -type f \
      | { grep -v '/\.build-mcpp/' || true; } | head -1)
test -n "$ext" || { echo "FAIL: no native extension"; find target -name 'fast_ops*' | head; exit 1; }
"$py" verify.py "$(dirname "$ext")"
