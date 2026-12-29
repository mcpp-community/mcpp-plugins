#!/usr/bin/env bash
# The family `layout-*`: the feature alone places the products where Cargo and
# xmake write theirs, the engine's own path stays, the other layout's files go
# when the project changes its layout, and `mcpp clean` removes what was placed.
# Runs $MCPP on a copy of tests/layout-consumer, on any host.
set -euo pipefail
: "${MCPP:?MCPP names the mcpp to check}"
root=$(cd "$(dirname "$0")/../.." && pwd)
manifest_root=$root
if command -v cygpath > /dev/null; then manifest_root=$(cygpath -m "$root"); fi   # the form mcpp reads on Windows
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -R "$root/tests/layout-consumer/." "$work"
rm -rf "$work/target" "$work/build"
sed "s|path = \"../..\"|path = \"$manifest_root\"|" "$root/tests/layout-consumer/mcpp.toml" > "$work/mcpp.toml"
cd "$work"

fail() { echo "::error::$1"; find . -name "layout-consumer*" -not -path "./target/.build/*" | sort; exit 1; }
exe() { [ -f "$1" ] || [ -f "$1.exe" ]; }

"$MCPP" build
exe target/debug/layout-consumer || fail "layout-cargo: no target/debug/layout-consumer after mcpp build"
"$MCPP" build --release
exe target/release/layout-consumer || fail "layout-cargo: no target/release/layout-consumer after mcpp build --release"
compgen -G "target/*/release/bin/layout-consumer*" > /dev/null || fail "the engine's own path is gone"

sed -i.bak 's/layout-cargo/layout-xmake/' mcpp.toml && rm mcpp.toml.bak
"$MCPP" build --release
placed=(build/*/*/release/layout-consumer*)
[ -f "${placed[0]}" ] || fail "layout-xmake: nothing below build/<platform>/<architecture>/release"
[ "$("${placed[0]}" | tr -d '\r')" = "layout-consumer" ] || fail "the placed program does not run"
exe target/release/layout-consumer && fail "the files of the layout the project left are still there"

"$MCPP" clean
[ ! -e build ] || fail "mcpp clean left build/"
echo "layout-*: ok"
