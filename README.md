# FreeBSD App (FBA) Runtime

FBA is an experimental FreeBSD application sandbox proof of concept. The
project explores installing an app image, viewing its metadata, listing and
removing installed apps, and launching an app in a per-app jail.

This repository is independent of the FreeBSD Project. FBA is not compatible
with Linux Flatpak, is not a replacement for FreeBSD packages, and is not ready
for everyday use.

## Current status

The runtime source has **not been built or run on FreeBSD as part of this
publication**. Treat it as code for review and disposable-VM experiments only.
Do not use it on a system whose firewall or network configuration must remain
available.

The intended initial target is FreeBSD 15.1 amd64. That target is not yet
verified. Package format, app compatibility, and security isolation need
FreeBSD build and runtime validation before any support claim.

## Build

On a FreeBSD host, install the `libucl` dependency and build:

```sh
pkg install libucl
make
```

This produces the `fba` executable in the repository root. The current
Makefile links against FreeBSD's `libucl`, `libarchive`, and `libmd`.

## Prototype commands

```sh
./fba info ./app.fba
doas ./fba install ./app.fba
doas ./fba list
doas ./fba run --user alice org.r-freebsd.Example
doas ./fba uninstall org.r-freebsd.Example
```

The administrative commands need root privileges for jail and PF operations.
The app process is intended to run as the named ordinary user. This prototype
does not use polkit; a future desktop frontend should request authorization
through a narrowly scoped helper supported by the target system.

## Sandbox and network behavior

The prototype accepts format version 1, provides no host filesystem grants,
and exposes only the inherited terminal device. Apps without network access
run in a VNET jail without an external interface. For apps that request
network access, the current design allows DNS to the host's configured
resolver and TCP port 443 to public IPv4 destinations; private, reserved,
HTTP, and IPv6 traffic is blocked.

Network runs use temporary PF rules and temporarily change IPv4 forwarding.
The code refuses to start a network run when PF is enabled or already has a
ruleset, then attempts to restore the forwarding setting on exit. These
system-wide interactions and the jail restrictions are **not verified**.
Do not try network-enabled runs outside a disposable VM after reviewing the
code and confirming the VM can be recovered.

## Known gaps

This is not a production package manager. It has no image signature
verification, upgrades, graphical interface, desktop portals, writable
filesystem grants, or integration with an existing PF anchor. Packages must
match the host FreeBSD release and architecture. There is no verified clean
install, launch, upgrade, or uninstall workflow yet.

Contributions should preserve the prototype status in documentation until
FreeBSD build, runtime, security, and package lifecycle checks have actually
been completed. See [AGENTS.md](AGENTS.md) for project development guidance and
[the organization guide](https://github.com/r-FreeBSD/.github) for community
policies.
