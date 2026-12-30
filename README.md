# FreeBSD App (FBA) Runtime

FBA builds application source into self-contained `.fba` bundles and launches
their applications as ordinary users in FreeBSD jails managed by AppJail. Its goal is a BSD application
distribution and sandboxing system with trusted packages, managed runtimes,
permissions, updates, rollback, and desktop integration.

This project is independent of the FreeBSD Project. The current implementation
is an **experimental CLI runtime**, not a finished desktop distribution system.
Linux Flatpak files are not compatible with FBA. FreeBSD packages remain the
source of the host runtime's dependencies and can supply an app image's files.

## Start here

The [plain-language getting started guide](docs/GETTING-STARTED.md) walks through
setup, an offline first app, choosing a language, everyday commands and
permissions, with screenshots. Start with a console sample if the host has not
been prepared for graphical or internet-enabled apps.

![Hello World FBA on FreeBSD, showing saved greetings, isolated Wayland and software graphics](docs/images/hello-world.png)

Recorded Hello World UI demo: FreeBSD 15.1 amd64, runtime 0.4.1, ordinary UID
1001, software graphics and separately approved HTTPS access. This shows the
existing UI; current install/staging results are recorded separately.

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

## Status

The core workflow has been built and exercised in a disposable **FreeBSD
15.1-RELEASE amd64** VM. It includes Ed25519 bundle verification, publisher-pinned
updates, rollback, ordinary-user jail launch, persistent per-user app data, and
cleanup on cancellation. See [AppJail backend validation](docs/BACKEND-VALIDATION.md),
[internet/GPU validation](docs/ACCESS-VALIDATION.md) and
[initial runtime validation](docs/VALIDATION.md) for the
exact checks and limits, and [completion gates](docs/PROJECT_NOTES.md) for the
work remaining before a release can claim the full application platform.

GUI bundles can use an isolated Wayland compositor, read-only opening,
user-approved Save As, filtered notification and accessibility buses, and explicit GPU/audio/camera
permissions. The Hello World UI demonstrates file consent, HTTPS, audio output,
accessible controls and live status announcements. Legacy nested X11 remains
available for older bundles. See [desktop permissions](docs/DESKTOP.md) and
[native desktop validation](docs/DESKTOP-VALIDATION.md) for the tested boundaries.

Internet-enabled apps use administrator-provisioned PF hooks and isolated VNETs.
FBA adds restrictions without pass rules; host rules alone authorize traffic.
Launch preserves unrelated rules, tables, states and forwarding policy. Unsupported
PF configurations fail closed, including the old quick-hook/floating-state setup.
See [network/device provisioning](docs/NETWORK.md) and the
[host-policy regression evidence](docs/FIREWALL-VALIDATION.md).

This remains experimental: full standard desktop portals, physical GPU/camera
qualification, resource quotas and independent security review are release gates.
Use disposable VMs and trusted test applications. See the [security model](docs/SECURITY.md).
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

![Native FreeBSD Save As dialog naming the requesting FBA and letting the user choose a new file](docs/images/save-as-dialog.png)

Actual runtime 0.4.4 dialog on FreeBSD 15.1 amd64, invoked by the ordinary-user
Hello World sample under the separate offline test ID `org.r-freebsd.SaveDemo`.

## Imagine as an FBA

[The Imagine example](examples/imagine/README.md) packages the real Rust desktop
app with local Oqelith image generation and user-approved PNG export. Its default
recipe uses CPU-only inference and disables networking and host-folder access.
An optional GPU grant permits hardware acceleration under the host's policies.
See [image permissions and setup](docs/IMAGE-GENERATION.md) and
[native validation](docs/IMAGE-GENERATION-VALIDATION.md).

![Imagine FBA confirms export of a real Oqelith-generated image on FreeBSD](docs/images/imagine-generation/imagine-saved.png)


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
the graphical example. See [language validation](docs/LANGUAGE-VALIDATION.md)
for demonstrated versions and limits.

![Native Zig, Go, Java and Objective-C FBA console demonstration](docs/images/native-language-demo.png)

Fresh FreeBSD 15.1 amd64 demonstration with runtime 0.4.3: each app runs as
ordinary UID 1001 in its own jail, with internet off and its own launch counter.
See the [screenshot sources](docs/images/README.md) for capture details.

## Build your app with GitHub Actions

For an existing app repository, the [GitHub Action guide](docs/GITHUB-ACTION.md)
shows how to use your source and FBA recipe in a workflow and retrieve the built
bundle. Use the per-language examples as starting points for your recipe.

## Build and install the host runtime

On FreeBSD:

```sh
pkg install appjail libucl doas python3 xephyr socat xauth \
  sway xdg-dbus-proxy py312-pygobject gtk3
make
# Run the install step as administrator, or stage it with DESTDIR.
make install
```

The Python SDK and graphical frontend use the native `python3` command.
Compilers are build-host tools; the example uses the `rust` package.

The demonstrated installation uses `PREFIX=LOCALBASE=/usr/local`. `DESTDIR`
staging is verified; custom runtime prefixes are not yet qualified. The runtime links
against `libucl`, `libarchive`, `libcrypto`, and `libjail`. `libarchive` can come
from base or ports; native package metadata records the library provider
actually selected by the build. Build and staging do not change firewall or authorization policy.
Install executables only into directories controlled by root.
`make package` creates an experimental native package in `dist/`, recording the
installed runtime dependency versions. Its file ownership is explicitly
root/wheel even when built as an ordinary user.

`make install` installs `bin/fba` and `libexec/fba-run-helper`, both without
setuid bits. To allow an ordinary desktop account to launch installed apps,
an administrator can add the account-specific rule from
[doas.conf.sample](packaging/freebsd/doas.conf.sample) to the existing doas
policy. The sample requires authentication and authorizes only the launch
helper. Do not replace an existing policy or grant unrestricted access to FBA
administrative commands just to enable launch.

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
# As administrator:
fba update --key publisher --signature ./example-v2.fba.sig ./example-v2.fba
fba rollback org.r-freebsd.Example
fba uninstall org.r-freebsd.Example
```

Ordinary-user launch invokes native doas authorization. The helper accepts one
app ID and runs it as the authenticated invoking account; it accepts no command
or user override. Administrators can explicitly use
`fba run --user alice org.r-freebsd.Example` for VM testing.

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

FBA currently serializes launches and administrative changes. A second operation
fails while an app is running. Stop the app before updating or removing it.
SIGINT, SIGTERM, and SIGHUP trigger app teardown; jail removal terminates any
remaining jailed processes before the state mount is unmounted.

SIGKILL, host crashes, and failed unmounts can leave resources behind. FBA refuses
to launch or mutate an app with a surviving jail or image mount. In the test VM,
inspect `jls -n` and `mount -p`, remove only that app's jail, then unmount its
`/.fba-state` mount. Never recursively delete an image with a live mount. Do not
remove `/var/db/fba/data` as part of image cleanup. Hidden install staging and
unselected revision directories can remain after abrupt interruption; inspect
and back them up before administrator cleanup.

Bundles currently require the exact host release string and architecture, and
IDs start with `org.r-freebsd.`. Review the
[bundle authoring guide](docs/BUNDLES.md) before building an image. Shared runtime
ABIs, broader publisher namespaces, and patch-level compatibility remain gates.

## Development

```sh
pkg install python3 py312-sqlite3
make test
# Only inside a disposable FreeBSD VM, after make install:
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 FBA_TEST_SDK=1 make test
```

See [tests](tests/README.md), [AGENTS.md](AGENTS.md), and the
[organization guide](https://github.com/r-FreeBSD/.github). Preserve the
experimental status until the documented release gates have evidence.
