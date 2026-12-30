# FreeBSD App (FBA) Runtime

FBA installs self-contained FreeBSD application bundles and launches their
applications as ordinary users in per-app jails. Its goal is a BSD application
distribution and sandboxing system with trusted packages, managed runtimes,
permissions, updates, rollback, and desktop integration.

This project is independent of the FreeBSD Project. The current implementation
is an **experimental CLI runtime**, not a finished desktop distribution system.
Linux Flatpak files are not compatible with FBA. FreeBSD packages remain the
source of the host runtime's dependencies and can supply an app image's files.

## Status

The core workflow has been built and exercised in a disposable **FreeBSD
15.1-RELEASE amd64** VM. It includes Ed25519 bundle verification, publisher-pinned
updates, rollback, ordinary-user jail launch, persistent per-user app data, and
cleanup on cancellation. See [validation evidence](docs/VALIDATION.md) for the
exact checks and limits, and [completion gates](docs/PROJECT_NOTES.md) for the
work remaining before a release can claim the full application platform.

Network-enabled applications currently **cannot launch**. FBA refuses those
requests without changing PF, interfaces, routes, or IP forwarding. Desktop
portals, graphics/audio device access, repository discovery/downloads, shared
runtime management, and resource quotas are not implemented. Use disposable
VMs and trusted test applications; this is not a production isolation claim.
FreeBSD is the initial target; other BSDs require separate backends or validation.

## Build and install the host runtime

On FreeBSD:

```sh
pkg install libucl doas
make
# Run the install step as administrator, or stage it with DESTDIR.
make install
```

The default prefix is `/usr/local`; `PREFIX`, `LOCALBASE`, and `DESTDIR` are
supported. Compile for the intended prefix before installing. The runtime links
against `libucl` from ports and `libarchive`, `libcrypto`, and `libjail` from the
base system. Build and staging do not change firewall or authorization policy.
Install executables only into directories controlled by root.
`make package` creates an experimental native package in `dist/`, recording the
installed libucl and doas dependency versions. Its file ownership is explicitly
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

Each user receives a separate writable home at `/.fba-state` inside the jail.
Its backing directory is `/var/db/fba/data/<uid>/<app-id>`, with mode 0700 and
that user's ownership. Runtime-controlled parent directories keep privileged
mount sources stable. XDG config/data/cache/state paths and `TMPDIR` point into
that private home. No other host filesystem grants are available. User data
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
pkg install python314
make test PYTHON=python3.14
# Only inside a disposable FreeBSD VM, after make install:
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 make test PYTHON=python3.14
```

See [tests](tests/README.md), [AGENTS.md](AGENTS.md), and the
[organization guide](https://github.com/r-FreeBSD/.github). Preserve the
experimental status until the documented release gates have evidence.
