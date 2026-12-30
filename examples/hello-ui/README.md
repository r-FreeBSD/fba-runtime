# Compile and run a Hello World FBA

This example turns Rust source into an `.fba` and launches a native egui window
inside a FreeBSD jail. The app has a sidebar, a **Say hello** button, a persistent
greeting counter, an explicit **Check internet** button, graphics status, and a
**Close app** button. The runtime and build tools are in
this repository; no Linux container or Linux Flatpak file is involved.

The demonstrated target is **FreeBSD 15.1-RELEASE amd64**. Use a disposable VM
for this experimental runtime. Source compilation and the GUI run as an ordinary
user; only installation and jail lifecycle operations require authorization.

## 1. Install the tools

As administrator, from the repository root:

```sh
pkg install libucl doas python3 xephyr socat xauth rust \
  mesa-dri mesa-libs libXcursor libXi libXrandr libxkbcommon
make
make install
```

An X11 desktop session is required for the visible demo. Merge the
account-specific rule from `packaging/freebsd/doas.conf.sample` into your existing
doas policy, replacing `alice` with your desktop account. The sample requires
authentication. It permits the fixed launch helper, not arbitrary root commands.
Do not add `keepenv` or disable X access control.

If using the installed native SDK package rather than a source checkout,
copy the included sample into a new writable directory as your ordinary user:

```sh
fba_demo_dir=$(mktemp -d "$HOME/hello-fba.XXXXXX")
cp -R /usr/local/share/examples/fba-runtime/hello-ui/. "$fba_demo_dir/"
chmod -R u+w "$fba_demo_dir"
cd "$fba_demo_dir"
```

The sample requests internet and optional GPU render-node access. Before launch,
an administrator must integrate the scoped PF hooks and IPv4 forwarding described
in [NETWORK.md](../../docs/NETWORK.md), preserving the existing firewall policy.
Without that provisioning, internet-enabled launch fails closed. For an offline
demo, set `app.permissions.network` to `false` before building. No GPU hardware
is required: software rendering remains available.

## 2. Compile source into an app bundle

From your ordinary account, in this directory:

```sh
fba build fba.json
```

The recipe runs `cargo build --release --locked`, copies the native executable,
collects its shared libraries, includes explicitly listed libraries loaded at
runtime, and packages app data, X11 compose tables, manifests, and license
notices. It validates the resulting image with `fba info` before publishing the
local output:

```text
dist/org.r-freebsd.HelloUI.fba
```

`Cargo.lock` pins dependency versions. `third-party-licenses/ORIGINS.md` records
pinned upstream notices missing from some published crate archives. The bundle
also carries native package attribution, Rust and font notices, and runtime
library hashes. Changing dependencies requires reviewing those notices again.

To choose an output location:

```sh
fba build fba.json --output ./dist/hello-world.fba
```

The recipe is trusted build code. Review it before execution and build unfamiliar
source in an isolated environment. The SDK refuses to compile as root or on Linux.
It orchestrates the existing compiler; it does not translate Linux binaries.

## 3. Install the FBA

Inspect the generated bundle as your ordinary account:

```sh
fba info ./dist/org.r-freebsd.HelloUI.fba
```

As administrator, install this locally built development image:

```sh
fba install --allow-unsigned ./dist/org.r-freebsd.HelloUI.fba
```

`--allow-unsigned` is explicit development mode. For distribution, sign the exact
bundle and enroll a trusted publisher key using the instructions in
[`docs/BUNDLES.md`](../../docs/BUNDLES.md). App bundles contain executables and
must not automatically enroll their own trust keys.

## 4. Launch the installed UI

Back in your ordinary desktop account:

```sh
fba run org.r-freebsd.HelloUI
```

After native authorization, the frontend creates a dedicated, authenticated
Xephyr display and a private Unix socket proxy. The root helper sees neither
your desktop cookie nor your desktop display socket. It creates the app jail,
mounts private app state, drops to the authenticated user, and executes the
bundled program. The app receives only its dedicated display and basic
null/zero/random devices. Internet access uses a dedicated VNET and child PF
anchor. Optional GPU access exposes only render nodes the caller could already
open; no display-control device is passed through.

The app window displays the actual UID. Click **Say hello** and observe the saved
count increase. Use **Tab** to move keyboard focus and **Space** to activate a
focused button. Click **Check internet** to request `https://example.com/` with
TLS certificate verification; no request is sent at startup. Check the text
permission, device availability, and actual renderer. `llvmpipe` means software
rendering even when GPU permission is requested. Open **How it works** for the source-to-window explanation.

Click **Close app**, then run the same launch command again. The greeting count
remains. The saved file lives at `/.fba-state/greeting-count` inside the jail,
backed by `/var/db/fba/data/<uid>/org.r-freebsd.HelloUI/greeting-count` on the host.
The executable and libraries come from the installed FBA; the SDK source tree is
not mounted into the app.

## 5. Update and remove

Change the app source and its recipe version, then rebuild as your ordinary
account. After closing the app, an administrator can update the development image:

```sh
fba update --allow-unsigned ./dist/org.r-freebsd.HelloUI.fba
fba rollback org.r-freebsd.HelloUI
fba uninstall org.r-freebsd.HelloUI
```

Updates and rollback change image revisions while preserving app data. Uninstall
also preserves data. Back it up before an explicit administrator removal.

The relative documentation links below refer to a source checkout. Installed
runtime documentation is under `/usr/local/share/doc/fba-runtime/`.

## What the demonstration establishes

The source, `.fba`, installed image, live process UID/jail, interactive window,
and persisted counter can all be inspected. The recorded demonstration uses a
FreeBSD software X server and nested Xephyr, not a physical GPU or a complete
native desktop acceptance run. See [`docs/HELLO-UI-VALIDATION.md`](../../docs/HELLO-UI-VALIDATION.md)
for the initial demo, and [current internet/GPU validation](../../docs/ACCESS-VALIDATION.md)
for the 0.2.0 permission checks and native screenshots.

X11 transport still has a larger attack surface than a mature portal system.
This example does not establish secure desktop portals, filtered D-Bus,
Wayland, physical GPU acceleration, audio/camera access, screen-reader compatibility, or production
sandbox security. Linux, GhostBSD, NetBSD, and OpenBSD are not established by
this FreeBSD demonstration.
