# Hello Go FBA

A small Go console app demonstrating an ordinary-user FreeBSD jail, private
persistent state, and per-app network permissions. Start with the
[language guide](../languages/README.md) for permission behavior and prerequisites.

As administrator, install the build dependency:

```sh
pkg install go
```

From the repository root, as an ordinary build account:

```sh
fba build examples/hello-go/fba.json
fba info examples/hello-go/dist/org.r-freebsd.HelloGo.fba
```

This sample uses Go networking, filesystem and FreeBSD syscall APIs. CGO is disabled, and the Go runtime is linked into the executable. The recipe retains the Go license and patent notice. The build disables toolchain/module downloads and Go telemetry.

For local development, as administrator:

```sh
fba install --allow-unsigned examples/hello-go/dist/org.r-freebsd.HelloGo.fba
```

Then, as your authorized ordinary account:

```sh
fba run org.r-freebsd.HelloGo
```

Launch requires the narrow native authentication setup described in the
[host runtime guide](../../README.md#build-and-install-the-host-runtime).
Inside a disposable VM an administrator can alternatively use
`fba run --user alice org.r-freebsd.HelloGo` with an existing ordinary account.
The application itself still runs without root privileges.

Read [fba.json](fba.json) for the complete recipe and [build.sh](build.sh) for
its compiler command. The default declares no network, device or host-filesystem
grants. Follow the [internet demonstration](../languages/README.md#demonstrate-an-internet-grant)
to grant/revoke network access through a reviewed update while respecting the
host's existing firewall policy.

To remove the development image, as administrator:

```sh
fba uninstall org.r-freebsd.HelloGo
```

The launch counter remains in per-user app data. These unsigned examples are
for development; use the [publisher signing workflow](../../docs/BUNDLES.md#publisher-signatures)
for distribution. Native results and limitations are in
[LANGUAGE-VALIDATION.md](../../docs/LANGUAGE-VALIDATION.md).
