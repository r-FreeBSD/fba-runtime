# FreeBSD App (FBA) Runtime

FBA creates self-contained `.fba` bundles from application source or installed
FreeBSD packages. It launches apps as ordinary users in FreeBSD jails managed by
AppJail. Its goal is a BSD application distribution and sandboxing system with trusted packages, managed runtimes,
permissions, updates, rollback, and desktop integration.

This project is independent of the FreeBSD Project. The current implementation
is an **experimental CLI runtime**, not a finished desktop distribution system.
Linux Flatpak files are not compatible with FBA. FreeBSD packages remain the
source of the host runtime's dependencies and can supply an app image's files.

## Start here

The [plain-language getting started guide](docs/GETTING-STARTED.md) walks through
setup, an offline first app, choosing a language, everyday commands and
permissions. Start with a console sample if the host has not
been prepared for graphical or internet-enabled apps.

## Build your first app

The [Hello World UI walkthrough](examples/hello-ui/README.md) demonstrates the
complete source-to-window workflow with a Rust/egui app:

```sh
# As your ordinary build account, from the repository root:
fba build examples/hello-ui/fba.json
# As administrator, for this local development example:
fba install --allow-unsigned examples/hello-ui/dist/org.r-freebsd.HelloUI.fba
# Back in your ordinary desktop account:
fba run org.r-freebsd.HelloUI
```

The sample includes its source, locked Rust dependencies, build recipe, bundled
runtime library list, license notices, and a saved greeting counter. The build
recipe can also invoke a C/C++ or other native compiler through an argument
array. Compilation and GUI execution refuse root privileges.

## Package an existing FreeBSD app

Build an FBA from an installed FreeBSD package using its original executable.
The [existing-app guide](examples/existing-apps/README.md) shows how to bundle
the app's libraries, desktop data and license notices.

These apps are running as FBAs on FreeBSD 15.1 amd64 with Internet access off.

| [Mousepad](examples/existing-apps/README.md#mousepad) | [Galculator](examples/existing-apps/README.md#galculator) | [Evince](examples/existing-apps/README.md#evince) |
| --- | --- | --- |
| [![Mousepad showing two lines of text in a reopened document](docs/screenshots/freebsd-mousepad.png)](docs/screenshots/freebsd-mousepad.png) | [![Galculator displaying 12 above the keypad](docs/screenshots/freebsd-galculator.png)](docs/screenshots/freebsd-galculator.png) | [![Evince displaying page two of a PDF selected with FBA’s file picker](docs/screenshots/freebsd-evince.png)](docs/screenshots/freebsd-evince.png) |
| Edit and reopen a document in the app’s private storage. | Use the keypad or keyboard to calculate. | Open an approved PDF and use Save As when writable document access is enabled. |

## Status

The core workflow targets FreeBSD amd64. It includes Ed25519 bundle verification, publisher-pinned updates, rollback, ordinary-user jail launch, persistent per-user app data, and cleanup on cancellation.

GUI bundles can use an isolated Wayland compositor, read-only opening,
user-approved Save As, filtered notification and accessibility buses, and explicit GPU/audio/camera
permissions. The Hello World UI demonstrates file consent, HTTPS, audio output,
accessible controls and live status announcements. Legacy nested X11 remains
available for older bundles. See [desktop permissions](docs/DESKTOP.md) for the capability boundaries.

Internet-enabled apps use administrator-provisioned PF hooks and isolated VNETs.
FBA adds restrictions without pass rules; host rules alone authorize traffic.
Launch preserves unrelated rules, tables, states and forwarding policy. Unsupported
PF configurations fail closed, including the old quick-hook/floating-state setup.
See [network/device provisioning](docs/NETWORK.md).

FBA is experimental. Use disposable VMs and trusted test applications.
See the [security model](docs/SECURITY.md) for the runtime’s boundaries.
FreeBSD is the initial target; other BSDs require separate backends or validation.

FBA uses a private [AppJail backend](docs/BACKEND.md) for jail lifecycle.
Existing FBA bundles, permissions, Wayland and updates retain their interfaces.
Host AppJail configuration and firewall policy are not adopted or rewritten.

## Save to a chosen location

The updated Hello World UI includes **Save greeting as…**. With the separate
`file-save` permission, each export opens a host dialog where you choose a new
filename. The app cannot browse that folder or overwrite existing files.
Read the [Save As walkthrough and app integration guide](docs/SAVE-AS.md).
Saving works offline and does not change host firewall rules.

## Control an app's access

Open **About** from the launcher, or run `fba about org.r-freebsd.HelloUI`.
Close the app before changing a switch and authenticate when prompted. Changes
apply on its next launch and stay within the permissions declared by the bundle.
See [desktop permissions](docs/DESKTOP.md#change-an-installed-apps-permissions).

## Save and reopen approved documents

Compatible apps can use standard XDG **SaveFile** and writable single-file
opening when the administrator enables FBA's writable document view. You choose
the file in a host dialog. The app can reopen that approved document on later
launches of the same installation. Other files in the folder stay outside the
grant. Replacement requires your confirmation.

![Standard XDG SaveFile dialog demonstrated on FreeBSD](docs/screenshots/xdg-save-file.png)

Standard SaveFile on FreeBSD with administrator-enabled document access.
Read the [desktop document guide](docs/DESKTOP.md#standard-savefile-and-writable-documents)
for permissions, limits and FreeBSD FUSE setup. Turning off **File Save** hides
the writable view on the next launch. No firewall changes are needed for saving.

## Networking preview under review

[Zero-setup networking — PR #14](https://github.com/r-FreeBSD/fba-runtime/pull/14)
is under review. It proposes internet access on stock FreeBSD without PF setup
or forwarding changes. Active PF retains the managed path. A rejected policy
cannot silently fall back to another path. Follow the
[managed PF requirements](docs/NETWORK.md) when using main.

## More language examples

The repository includes complete console samples with source, compiler commands,
FBA recipes and step-by-step instructions:

- [Zig](examples/hello-zig/README.md)
- [Go](examples/hello-go/README.md)
- [Java with a bundled OpenJDK runtime](examples/hello-java/README.md)
- [Objective-C with libobjc2](examples/hello-objective-c/README.md)

All default to network off, no host-filesystem grants and no device grants.
The [language guide](examples/languages/README.md) explains output, persistent
state, permission updates and native testing. The Rust/egui Hello World remains
the graphical example.

## Build your app with GitHub Actions

For an existing app repository, the [GitHub Action guide](docs/GITHUB-ACTION.md)
shows how to use your source and FBA recipe in a workflow and retrieve the built
bundle. Use the per-language examples as starting points for your recipe.

## Build and install the host runtime

On FreeBSD:

```sh
pkg install appjail libucl pkgconf fusefs-libs3 doas polkit python3 xephyr socat xauth \
  sway dbus xdg-dbus-proxy py312-pygobject gtk3
make
# Run the install step as administrator, or stage it with DESTDIR.
make install
```

The Python SDK and graphical frontend use the native `python3` command.
Compilers are build-host tools; the example uses the `rust` package. See the
[existing FreeBSD app examples](examples/existing-apps/README.md) to build FBAs
from installed FreeBSD packages.

The installation uses `PREFIX=LOCALBASE=/usr/local`. Use `DESTDIR` for staging; custom runtime prefixes are not supported as a release target. The runtime links
against `libucl`, `libarchive`, `libcrypto`, and `libjail`. `libarchive` can come
from base or ports; native package metadata records the library provider
actually selected by the build. Build and staging do not change firewall or authorization policy.
Install executables only into directories controlled by root. Administrators
can enable [per-jail resource limits and app storage quotas](docs/BACKEND.md#resource-limits)
on FreeBSD hosts with RACCT and ZFS.
`make package` creates an experimental native package in `dist/`, recording the
installed runtime dependency versions. Its file ownership is explicitly
root/wheel even when built as an ordinary user.

`make install` installs `bin/fba` and its helpers without setuid bits.
To allow an ordinary desktop account to launch installed apps from a terminal,
an administrator can add the account-specific rule from
[doas.conf.sample](packaging/freebsd/doas.conf.sample) to the existing doas
policy. The default rule requires authentication for the launch helper. The
sample also contains separate opt-in rules for changing permissions and
uninstalling a specific app. Add only the rules the account needs.

## Verify and install an application

First obtain the publisher's Ed25519 public key through an independently
trusted channel. An administrator installs that public key as
`/usr/local/etc/fba/keys/<publisher>.pem`, owned by root, with no group or other
write access. The parent directories must also be controlled by root. A bundle
must never be allowed to install its own trust key.

```sh
fba info ./example.fba
fba verify --key publisher --signature ./example.fba.sig ./example.fba
# As administrator:
fba install --key publisher --signature ./example.fba.sig ./example.fba
```

`info` checks bundle structure and displays metadata; it does not authenticate
its publisher. `verify` authenticates the exact bundle bytes. Installation
verifies a private bounded snapshot before parsing or extracting it, and
validates the resulting image before publishing it.

For local development only, administrators can explicitly use
`fba install --allow-unsigned ./example.fba`. Unsigned apps remain development
installations; signed and unsigned update histories cannot be mixed.

## Use, update, and remove an application

```sh
fba list
fba run org.r-freebsd.Example
fba about org.r-freebsd.Example
# As administrator:
fba update --key publisher --signature ./example-v2.fba.sig ./example-v2.fba
fba rollback org.r-freebsd.Example
fba uninstall org.r-freebsd.Example
```

Terminal launch invokes native doas authorization. The helper accepts one
app ID and runs it as the authenticated invoking account; it accepts no command
or user override. Administrators can explicitly use
`fba run --user alice org.r-freebsd.Example` for VM testing.

### Manage app permissions in About

Open the **Hello World** launcher's menu and choose **About**. The About
window shows the app version and its permissions. Close the app, then use
each switch to change a permission for your account. Authorize the change in
your desktop's authentication prompt. Your selection takes effect the next
time the app runs and is kept across updates and rollbacks.

The desktop launcher needs a desktop that shows launcher actions, a running
system D-Bus, and your desktop's polkit authentication agent. New GUI app
installs create the launcher automatically. For an app installed before this
feature, an administrator can run `fba export-launcher org.r-freebsd.HelloUI`
once. `fba about org.r-freebsd.HelloUI` also opens the same panel from a terminal.

A switch can restore a permission the installed bundle already requests.
For example, you can turn off an app's internet access and turn it back on
later. Internet access still follows the administrator's network and firewall
policies. `fba app-permissions <app-id>` prints the current settings.

Select **Uninstall** in About and confirm to remove the installation for
all users while keeping their saved app data. Uninstall requires administrator
authentication. For terminal use, the sample doas policy includes a separate
optional rule for one specific app.

![Hello World About window with internet access off and graphics acceleration on](docs/screenshots/hello-world-about.png)

![Uninstall confirmation explains that saved app data is kept](docs/screenshots/hello-world-uninstall.png)

The screenshots show the About interface with Hello World example settings.

### Update and roll back

Updates require the same app ID and publisher key name. A complete new revision
is extracted before a single selection record switches active and previous
revisions. Rollback exchanges those two revisions. Interrupted extraction leaves
the active image unchanged. Older revision directories are retained until
uninstall; automatic garbage collection and power-loss durability are release
gates. Version strings are labels, not a semantic-version ordering policy.

GUI support exposes private per-app display sockets and the fixed null, zero,
random and urandom devices. Optional filtered buses, read-only opening, Save As consent and
directional media/GPU grants are described in [DESKTOP.md](docs/DESKTOP.md).
The host display cookie, control socket and unrestricted buses are not exposed.

Each user receives a separate writable home at `/.fba-state` inside the jail.
Its backing directory is `/var/db/fba/data/<uid>/<app-id>`, with mode 0700 and
that user's ownership. Runtime-controlled parent directories keep privileged
mount sources stable. XDG config/data/cache/state paths and `TMPDIR` point into
that private home. The [Save As portal](docs/SAVE-AS.md) can create one user-approved host file
(up to 64 MiB, new files only) without exposing its folder. No host folder grants
are available. User data
survives update, rollback, and uninstall; removal of data is a separate explicit
administrative operation after backup. Rollback does not reverse app data
migrations.

## Failure and recovery

Different apps can run at the same time. Each app has one running instance, and
cannot be updated or removed while it runs. SIGINT, SIGTERM, and SIGHUP send the
app SIGTERM and give it 5 seconds to save its work before it is killed; jail
removal then ends any remaining jailed processes before the state mount is
unmounted.

After a power loss, host crash or killed launcher, the next launch or change of
that app removes what the interrupted run left behind. FBA does this only for a
session it recorded, and only once the app's jail has no processes. It refuses to
launch or change an app with any other surviving jail or image mount. In that case,
in the test VM, inspect `jls -n` and `mount -p`, remove only that app's jail, then unmount its
`/.fba-state` mount. Never recursively delete an image with a live mount. Do not
remove `/var/db/fba/data` as part of image cleanup. Hidden install staging and
unselected revision directories can remain after abrupt interruption; inspect
and back them up before administrator cleanup.

Bundles run on the FreeBSD release they were built for and later releases of the
same major version, on the same architecture. Patch levels do not matter. IDs
start with `org.r-freebsd.`. Review the [bundle authoring guide](docs/BUNDLES.md) before building an image.

## Development

```sh
pkg install python3
make test
# Only inside a disposable FreeBSD VM, after make install:
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 FBA_TEST_SDK=1 make test
```

See [tests](tests/README.md), [AGENTS.md](AGENTS.md), and the
[organization guide](https://github.com/r-FreeBSD/.github).
