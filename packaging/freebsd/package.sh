#!/bin/sh
set -eu

: "${PREFIX:=/usr/local}"
: "${VERSION:=0.1.0}"
work=$(mktemp -d "${TMPDIR:-/tmp}/fba-package.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/root" dist
make install DESTDIR="$work/root" PREFIX="$PREFIX"
ucl_version=$(pkg query '%v' libucl)
doas_version=$(pkg query '%v' doas)
abi=$(pkg config ABI)
cat > "$work/manifest" <<MANIFEST
name: "fba-runtime"
version: "$VERSION"
origin: "sysutils/fba-runtime"
comment: "Experimental FreeBSD application bundle runtime"
desc: "Install authenticated app bundles and run ordinary-user applications in FreeBSD jails."
maintainer: "r-FreeBSD"
www: "https://github.com/r-FreeBSD/fba-runtime"
prefix: "$PREFIX"
abi: "$abi"
licenselogic: "single"
licenses: ["MIT"]
deps: {
  libucl: { origin: "textproc/libucl", version: "$ucl_version" },
  doas: { origin: "security/doas", version: "$doas_version" }
}
MANIFEST
cat > "$work/plist" <<'PLIST'
@(root,wheel,0555) bin/fba
@(root,wheel,0555) libexec/fba-run-helper
@(root,wheel,0444) share/doc/fba-runtime/README.md
@(root,wheel,0444) share/doc/fba-runtime/BUNDLES.md
@(root,wheel,0444) share/licenses/fba-runtime/LICENSE
@(root,wheel,0444) share/examples/fba-runtime/doas.conf.sample
PLIST
pkg create -M "$work/manifest" -p "$work/plist" -r "$work/root" -o dist
