# Install the FBA host tools on FreeBSD

For the first app build and everyday commands, start with
[Get started with FBA](../../docs/GETTING-STARTED.md). This page covers the host
installation and package layout.

The demonstrated location is `/usr/local` on FreeBSD 15.1 amd64. Other prefixes,
releases and architectures need separate qualification.

## Build and install

An administrator installs the host dependencies:

```sh
pkg install appjail libucl libslirp pkgconf fusefs-libs3 doas python3 xephyr socat xauth \
  sway dbus xdg-dbus-proxy py312-pygobject gtk3
```

From the repository root, build as an ordinary account:

```sh
make
```

Then, as administrator:

```sh
make install
```

Install into directories controlled by root. The host package and install target
provide the `fba` command, its fixed launch helpers, the SDK, desktop tools,
documentation, and example sources. Compilers such as Go or Zig are needed only
when building those examples; they are not required to launch a prebuilt FBA.

## Stage files without installing them on the host

Use `DESTDIR` to place the install tree in a separate writable directory. Run
this as an ordinary account after building:

```sh
make install DESTDIR=/tmp/fba-stage PREFIX=/usr/local
```

The staged command is `/tmp/fba-stage/usr/local/bin/fba`. Helpers and their
configuration are under `/tmp/fba-stage/usr/local/libexec`. Documentation and
sample sources are under the staged `share` directory. Staging does not install
app bundles, enroll trust keys or change host firewall or authentication policy.

Repeated staging into the same `DESTDIR` was checked as an ordinary user on
FreeBSD 15.1. Reinstalling replaces FBA's links without writing through them into
the host AppJail tree. The generated FBA configuration is replaced atomically,
including when the old file is read-only. A configuration path that is a
directory, or points to a directory, is refused without changing that directory.

The install regression checks are described in [tests/README.md](../../tests/README.md).

## Create a native package

With the host dependencies installed, run as your ordinary build account:

```sh
make package
```

The package is written to `dist/`. Its file list records root/wheel ownership,
even when an ordinary user builds it. Executables are mode 0555 with no setuid
bits; configuration, scripts and example sources are read-only. Compiled sample
outputs and build caches are excluded.

The package includes the Rust UI example and the Zig, Go, Java and Objective-C
console sources under `/usr/local/share/examples/fba-runtime`. Copy examples to
a writable directory before building or changing their recipes.

## Authorize launch for an account

`doas.conf.sample` is an example, not an automatically enabled policy. An
administrator should replace `alice` with the intended account and merge the
rule into the existing doas configuration:

```text
permit alice as root cmd /usr/local/libexec/fba-run-helper
```

Keep authentication enabled and preserve the existing rules. The helper accepts
an installed app ID and launches it as the authenticated caller. It does not
accept an arbitrary shell command or a different user. The app and its GUI run
without root privileges.

## Preserve existing host settings

Installing FBA does not install trust keys, apps or user data, and does not load
firewall rules, enable services, enable PF or turn on forwarding. Keep those
settings separate when upgrading or removing the host tools.

FBA installs its own AppJail configuration beneath `libexec/fba-appjail`. It does
not replace the host's AppJail configuration. See
[backend ownership and recovery](../../docs/BACKEND.md) for administrator details.
AppJail remains a native dependency with its own package and license notices.

An internet-enabled app needs an administrator-reviewed setup that meets
[NETWORK.md](../../docs/NETWORK.md). Host firewall denials remain authoritative.
Leave the app offline if that setup would conflict with host policy; do not
replace or disable the firewall to run a sample.
