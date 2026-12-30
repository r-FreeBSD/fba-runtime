# Hello Objective-C FBA

A small Objective-C console app demonstrating an ordinary-user FreeBSD jail, private
persistent state, and per-app network permissions. Start with the
[language guide](../languages/README.md) for permission behavior and prerequisites.

As administrator, install the build dependency:

```sh
pkg install libobjc2
```

From the repository root, as an ordinary build account:

```sh
fba build examples/hello-objective-c/fba.json
fba info examples/hello-objective-c/dist/org.r-freebsd.HelloObjectiveC.fba
```

The sample dispatches an Objective-C class method through libobjc2, then calls the shared FreeBSD C probe. The SDK bundles libobjc2, its dependencies and package license notices. It uses no Foundation/AppKit GUI APIs; GNUstep GUI support and Apple-framework portability are separate work.

For local development, as administrator:

```sh
fba install --allow-unsigned examples/hello-objective-c/dist/org.r-freebsd.HelloObjectiveC.fba
```

Then, as your authorized ordinary account:

```sh
fba run org.r-freebsd.HelloObjectiveC
```

Launch requires the narrow native authentication setup described in the
[host runtime guide](../../README.md#build-and-install-the-host-runtime).
Inside a disposable VM an administrator can alternatively use
`fba run --user alice org.r-freebsd.HelloObjectiveC` with an existing ordinary account.
The application itself still runs without root privileges.

Read [fba.json](fba.json) for the complete recipe and [build.sh](build.sh) for
its compiler command. The default declares no network, device or host-filesystem
grants. Follow the [internet demonstration](../languages/README.md#demonstrate-an-internet-grant)
to grant/revoke network access through a reviewed update while respecting the
host's existing firewall policy.

To remove the development image, as administrator:

```sh
fba uninstall org.r-freebsd.HelloObjectiveC
```

The launch counter remains in per-user app data. These unsigned examples are
for development; use the [publisher signing workflow](../../docs/BUNDLES.md#publisher-signatures)
for distribution. Native results and limitations are in
[LANGUAGE-VALIDATION.md](../../docs/LANGUAGE-VALIDATION.md).
