#!/usr/bin/env bash
# The xlings a job gives mcpp when the engine's own cannot read the index it needs.
#
#   bash .github/scripts/install-xlings.sh 2026.12.18.1     # prints the binary's path
#
# WHY A JOB NEEDS IT. A release of mcpp pins the xlings it ships, and that
# xlings reads the package index as of its own release: mcpp 2026.12.18.1 ships
# xlings 2026.12.5.3, whose index names `xim:curl@8.21.0` at a curl.se address
# curl.se has since removed (HTTP 404), and `xim:msvc` and `xim:wix` depend on
# that curl. xim-pkgindex#2148 added a byte-identical fallback, which only an
# xlings 2026.12.18.1 or later reads. The engine takes the xlings named by
# `MCPP_VENDORED_XLINGS` as its own and copies it into its home, so the job
# installs the newer one and names it there; the index it reads comes with it.
#
# THE INSTALLER IS THE PROJECT'S OWN, at the tag of the version it installs, so
# the script that runs is the script that was released with that xlings.
#
# The path goes to stdout and everything else to stderr, so a caller can write
# `XL=$(bash .github/scripts/install-xlings.sh ...)`.
set -euo pipefail

version=${1:?usage: install-xlings.sh <xlings version>}
base="https://raw.githubusercontent.com/openxlings/xlings/v${version}/tools/other"

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \
            "\$env:XLINGS_VERSION='${version}'; irm ${base}/quick_install.ps1 | iex" >&2
        xl="$(cygpath -u "$USERPROFILE")/.xlings/bin/xlings.exe" ;;
    *)
        curl -fsSL --retry 3 --retry-all-errors "${base}/quick_install.sh" | bash -s "v${version}" >&2
        xl="$HOME/.xlings/bin/xlings" ;;
esac

[ -f "$xl" ] || { echo "install-xlings: no xlings at $xl after the installer ran" >&2; exit 1; }
# What the file answers is the criterion; where the installer put it is not.
got=$("$xl" --version 2>&1 | head -1)
case "$got" in
    *"$version"*) ;;
    *) echo "install-xlings: $xl answers '$got', not $version" >&2; exit 1 ;;
esac
echo "$xl"
