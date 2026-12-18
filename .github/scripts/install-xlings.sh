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
# HOW. Linux and macOS run the project's own installer at the tag of the version
# it installs, so the script that runs is the one released with that xlings. On
# Windows that installer (`quick_install.ps1`) stops in Windows PowerShell 5.1,
# which the runner starts, with "The 'Range' header must be modified using the
# appropriate property or method" while it probes the release sources, so the
# script does what the installer does after it: it downloads the release's
# bundle, checks the sha256 the release publishes beside it, unpacks it, and
# runs the bundle's own `xlings self install`.
#
# The path goes to stdout and everything else to stderr, so a caller can write
# `XL=$(bash .github/scripts/install-xlings.sh ...)`.
set -euo pipefail

version=${1:?usage: install-xlings.sh <xlings version>}
base="https://raw.githubusercontent.com/openxlings/xlings/v${version}/tools/other"

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        release="https://github.com/openxlings/xlings/releases/download/v${version}"
        asset="xlings-${version}-openkal-bundle.tar.gz"
        work=$(mktemp -d)
        trap 'rm -rf "$work"' EXIT
        curl -L -fsS --retry 3 --retry-all-errors -o "$work/$asset" "$release/$asset" >&2
        curl -L -fsS --retry 3 --retry-all-errors -o "$work/$asset.sha256" "$release/$asset.sha256" >&2
        want=$(cut -d' ' -f1 "$work/$asset.sha256" | tr -d '\r')
        have=$(sha256sum "$work/$asset" | cut -d' ' -f1)
        [ "$want" = "$have" ] || { echo "install-xlings: $asset is $have, the release states $want" >&2; exit 1; }
        tar -xzf "$work/$asset" -C "$work" >&2
        ( cd "$work/xlings-${version}-openkal-bundle" && ./bin/xlings.exe self install ) >&2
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
