#!/bin/sh
set -eu

: "${PREFIX:=/usr/local}"
: "${VERSION:=0.4.4}"
work=$(mktemp -d "${TMPDIR:-/tmp}/fba-package.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
mkdir -p "$work/root" dist
make install DESTDIR="$work/root" PREFIX="$PREFIX"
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
MANIFEST
for dependency in appjail libucl doas python3 xephyr socat xauth sway xdg-dbus-proxy py312-pygobject gtk3; do
    pkg query '  "%n": { origin: "%o", version: "%v" },' "$dependency" >> "$work/manifest"
done
printf '}\n' >> "$work/manifest"
cat > "$work/plist" <<'PLIST'
@(root,wheel,0555) bin/fba
@(root,wheel,0555) libexec/fba-run-helper
@(root,wheel,0555) libexec/fba-session-child
@(root,wheel) libexec/fba-appjail/bin/appjail
@(root,wheel) libexec/fba-appjail/share/appjail
@(root,wheel,0444) libexec/fba-appjail/etc/appjail/appjail.conf
@(root,wheel,0444) libexec/fba-appjail/template.conf
@(root,wheel,0444) libexec/fba-build.py
@(root,wheel,0444) libexec/fba-gui.py
@(root,wheel,0444) libexec/fba-portal.py
@(root,wheel,0444) libexec/fba-image.py
@(root,wheel,0444) share/doc/fba-runtime/README.md
@(root,wheel,0444) share/doc/fba-runtime/BUNDLES.md
@(root,wheel,0444) share/doc/fba-runtime/NETWORK.md
@(root,wheel,0444) share/doc/fba-runtime/DESKTOP.md
@(root,wheel,0444) share/doc/fba-runtime/SECURITY.md
@(root,wheel,0444) share/doc/fba-runtime/BACKEND.md
@(root,wheel,0444) share/doc/fba-runtime/FIREWALL-VALIDATION.md
@(root,wheel,0444) share/doc/fba-runtime/LANGUAGE-VALIDATION.md
@(root,wheel,0444) share/doc/fba-runtime/GETTING-STARTED.md
@(root,wheel,0444) share/doc/fba-runtime/GITHUB-ACTION.md
@(root,wheel,0444) share/doc/fba-runtime/INSTALL-VALIDATION.md
@(root,wheel,0444) share/doc/fba-runtime/SAVE-AS.md
@(root,wheel,0444) share/doc/fba-runtime/SAVE-AS-VALIDATION.md
@(root,wheel,0444) share/doc/fba-runtime/IMAGE-GENERATION.md
@(root,wheel,0444) share/doc/fba-runtime/IMAGE-GENERATION-VALIDATION.md
@(root,wheel,0444) share/doc/fba-runtime/images/README.md
@(root,wheel,0444) share/doc/fba-runtime/images/hello-world.png
@(root,wheel,0444) share/doc/fba-runtime/images/native-language-demo.png
@(root,wheel,0444) share/doc/fba-runtime/images/save-as-dialog.png
@(root,wheel,0444) share/doc/fba-runtime/HELLO-UI.md
@(root,wheel,0444) share/licenses/fba-runtime/LICENSE
@(root,wheel,0444) share/examples/fba-runtime/doas.conf.sample
PLIST
find examples -type d \( -name target -o -name dist -o -name build -o -name .zig-cache \) -prune -o -type f -print |
while IFS= read -r source; do
    relative=${source#examples/}
    printf '@(root,wheel,0444) share/examples/fba-runtime/%s\n' "$relative" >> "$work/plist"
done
find docs/images/imagine-generation -type f | sort | while IFS= read -r source; do
    printf '@(root,wheel,0444) share/doc/fba-runtime/%s\n' "${source#docs/}" >> "$work/plist"
done
find docs/evidence/image-generation -type f -name '*.json' | sort | while IFS= read -r source; do
    printf '@(root,wheel,0444) share/doc/fba-runtime/%s\n' "${source#docs/}" >> "$work/plist"
done
pkg create -M "$work/manifest" -p "$work/plist" -r "$work/root" -o dist
