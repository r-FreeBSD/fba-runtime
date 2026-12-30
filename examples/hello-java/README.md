# Hello Java FBA

A small Java console app demonstrating an ordinary-user FreeBSD jail, private
persistent state, and per-app network permissions. Start with the
[language guide](../languages/README.md) for permission behavior and prerequisites.

As administrator, install the build dependency:

```sh
pkg install openjdk21
```

From the repository root, as an ordinary build account:

```sh
LD_LIBRARY_PATH=/usr/local/openjdk21/lib/server:/usr/local/openjdk21/lib fba build examples/hello-java/fba.json
fba info examples/hello-java/dist/org.r-freebsd.HelloJava.fba
```

The small C ELF launcher executes the bundled JVM and supplies its class path and heap limits. The recipe includes the installed OpenJDK runtime directories, module data, configuration and legal notices. This favors a complete, inspectable runtime over a size-optimized image; it does not use the host JVM at launch. No procfs/fdescfs mounts or host JVM configuration changes are requested. Applications needing additional facilities require separate qualification.

The `LD_LIBRARY_PATH` prefix applies only to SDK dependency inspection during
the build; it lets `ldd` resolve OpenJDK's JVM libraries. It does not change
host library configuration or the sandbox's runtime environment.

For local development, as administrator:

```sh
fba install --allow-unsigned examples/hello-java/dist/org.r-freebsd.HelloJava.fba
```

Then, as your authorized ordinary account:

```sh
fba run org.r-freebsd.HelloJava
```

Launch requires the narrow native authentication setup described in the
[host runtime guide](../../README.md#build-and-install-the-host-runtime).
Inside a disposable VM an administrator can alternatively use
`fba run --user alice org.r-freebsd.HelloJava` with an existing ordinary account.
The application itself still runs without root privileges.

Read [fba.json](fba.json) for the complete recipe and [build.sh](build.sh) for
its compiler command. The default declares no network, device or host-filesystem
grants. Follow the [internet demonstration](../languages/README.md#demonstrate-an-internet-grant)
to grant/revoke network access through a reviewed update while respecting the
host's existing firewall policy.

To remove the development image, as administrator:

```sh
fba uninstall org.r-freebsd.HelloJava
```

The launch counter remains in per-user app data. These unsigned examples are
for development; use the [publisher signing workflow](../../docs/BUNDLES.md#publisher-signatures)
for distribution. Native results and limitations are in
[LANGUAGE-VALIDATION.md](../../docs/LANGUAGE-VALIDATION.md).
