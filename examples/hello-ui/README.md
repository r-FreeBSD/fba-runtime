# Compile and run a Hello World FBA

This example turns Rust source into an `.fba` and launches a native egui window
inside a FreeBSD jail. The app has a sidebar, a **Say hello** button, a persistent
greeting counter, an explicit **Check internet** button, read-only document sharing, user-approved Save As, audio output, graphics status, and a
**Close app** button. The runtime and build tools are in
this repository; no Linux container or Linux Flatpak file is involved.

The FBA host runtime uses AppJail for jail lifecycle; this sample bundle and
its permission/desktop contracts require no conversion.

The demonstrated target is **FreeBSD 15.1-RELEASE amd64**. Use a disposable VM
for this experimental runtime. Source compilation and the GUI run as an ordinary
user; only installation and jail lifecycle operations require authorization.

## 1. Install the tools

As administrator, from the repository root:

```sh
pkg install appjail libucl doas polkit python3 xephyr socat xauth rust \
  sway xdg-dbus-proxy py312-pygobject gtk3 \
  mesa-dri mesa-libs wayland libxkbcommon
make
make install
```

An active X11 or Wayland desktop session is required. The qualified host
fixture is Xvfb with a nested Sway compositor; the jailed app uses native Wayland. Merge the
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

To change the installed app's permissions, close Hello World, then open
its launcher's menu and choose **About**. In a desktop session with system
D-Bus and a polkit authentication agent, switch **Internet access** off
and authenticate in the desktop prompt. Start Hello World again and
select **Check internet** to see that access is disabled. Switch it back
on in About to restore the grant on the next launch.

For a terminal walkthrough, open About with the following command and use
the optional doas permission rule in `packaging/freebsd/doas.conf.sample`.

```sh
fba about org.r-freebsd.HelloUI
```

The **Uninstall** button requires separate administrator authorization and
keeps saved greetings.

After native authorization, the ordinary-user frontend creates an isolated Sway
compositor with Xwayland disabled. Only its private Wayland socket enters the
jail; its control socket and host display stay outside. The helper mounts app
state, configures the VNET/private devfs, drops privileges and executes the app.
Notification and accessibility buses are separately filtered. No unrestricted
host bus or host filesystem is exposed. See [desktop permissions](../../docs/DESKTOP.md).

The app window displays the actual UID. Click **Say hello** and observe the saved
count increase. Use **Tab** to move keyboard focus and **Space** to activate a
focused button. Click **Check internet** to request `https://example.com/` with
TLS certificate verification; no request is sent at startup. Check the text
permission, device availability, and actual renderer. `llvmpipe` means software
rendering even when GPU permission is requested. Click **Open a document**: the host chooser names the requesting app and asks you
to share one regular file read-only. Only that selected file descriptor enters
the jail, with a bounded preview. Cancel to share nothing. **Test audio output**
submits a short silent playback buffer; microphone access remains denied. The
camera line reports availability; this sample does not capture video. The
**Text scale** slider supports 100–200%, with scrolling at larger scales.
Controls expose names, roles, focus and live status through AccessKit/AT-SPI.
Open **How it works** for the source-to-window explanation.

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

## Scope and limitations

The sample illustrates desktop permissions, per-user state and isolated Wayland.

These file choosers are FBA-specific brokers, not the full XDG portal suite.
Physical GPU acceleration/camera capture, a native host Wayland session, broader
assistive technology coverage and production sandbox security remain unqualified.
See the [security model](../../docs/SECURITY.md).
Linux, GhostBSD, NetBSD and OpenBSD are not established by this FreeBSD demo.

## Export a greeting with Save As

The sample declares `file-save` separately from `file-open`. Click **Save greeting
as…**, choose a folder you own and a **new** filename in the host dialog, then
press **Save new file**. The exported text contains the greeting count. Cancel
creates nothing, and existing files are never replaced. Saving works offline;
set `app.permissions.network` to `false` before building if your host is not
provisioned for the sample's internet demonstration. Do not change firewall
rules just to try Save As.

The app waits for the broker's completed-save confirmation. Its Rust client is
[`src/portal.rs`](src/portal.rs); call `portal::save_file(bytes)` with encoded text
or image content. `Some(())` confirms saving and `None` means cancellation.
The app receives no host filename, directory or writable destination descriptor.
The initial maximum is 64 MiB. See the [complete Save As guide](../../docs/SAVE-AS.md)
for the wire protocol, developer integration and failure recovery.

## Appearance

This sample uses the requested dark surfaces, blue accents, generous spacing
and readable controls. It intentionally packages egui's default fonts because
the sample image exposes no host font directories. Host theme and system-font
synchronization are not implemented; this is a documented sample limitation,
not a claim of native desktop appearance or screen-reader speech compatibility.
