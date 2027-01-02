# Building a bundle

Use `fba build <recipe.json>` to compile trusted source and assemble an image.
The [Hello World UI recipe](../examples/hello-ui/fba.json) is a complete example.
A recipe has an `app` manifest and a `build` object with an argument-array
`command`, output `binary`, optional native `libraries` loaded through dlopen,
and `resources` mapping source files or directory trees to image-relative targets. The SDK runs
on the target FreeBSD host as an ordinary user, collects ELF dependencies and
notices, records library hashes in `runtime-packages.json`, and validates the
archive before atomically replacing the output. A failed compile leaves the
previous output intact. `--output` selects another destination.

The initial SDK supports native ELF applications and FreeBSD package-managed
libraries in the base and `/usr/local` runtime prefixes. It does not infer
plugins or runtime data from dlopen calls; declare those in the recipe. Rust
projects use their locked Cargo metadata. Missing notices require reviewed,
pinned upstream license files supplied through `build.resources`. The example
shows this explicitly. Building does not install the app or enroll trust keys.

Directory resources retain their relative layout and include regular files;
internal file symlinks are copied as regular files. Escaping links, directory
aliases and special files are rejected. ELF files in resource trees are inspected
for dependencies. A resource that explicitly supplies the identical library at
its original image path is copied once; conflicting or duplicate destinations
remain errors. Runtime data and dynamically loaded modules must still be included
explicitly, with their license notices.

See the [language samples](../examples/languages/README.md) for Zig, Go, Java and
Objective-C recipes. Java uses a native ELF launcher because the runtime command
currently receives only argv[0]; its bundled JVM, class path and heap settings
are explicit in that launcher. The build-only JVM library path is documented in
the Java example. Neither the builder nor the examples modifies host firewall
rules or grants installed apps new permissions.

An FBA v1 bundle is a tar archive, optionally gzip-compressed. It contains its
own application, loader, libraries, data, license notices, and root
`manifest.json`. Dependencies must exist inside the image; host libraries are
not mounted into it. There is no Linux compatibility layer.

## Package an existing FreeBSD application

When the application's FreeBSD package is already installed on your build
machine, set `build.package` to its package name and `build.binary` to the
absolute path of its installed native executable. Omit `build.command`. FBA
checks that the package owns the executable, copies it byte for byte, and
includes the package notices under `licenses/application/`. Set `app.license_file`
to a file inside that directory. Use `build.resources` for data such as GTK
schemas, menu definitions and keyboard layouts. Use `build.libraries` or
`build.resources` for plugins the app loads at runtime.

See the [existing FreeBSD app examples](../examples/existing-apps/README.md)
for complete working recipes that use stock package binaries.

Create the image on the oldest FreeBSD release you intend to support, on the
intended architecture. Retain the
origin, exact versions, and licenses of everything copied from FreeBSD packages
or upstream sources. Do not copy a developer's home, secrets, package signing
keys, device nodes, or host configuration into an image.

A minimal manifest:

```json
{
  "format": "fba",
  "format_version": 1,
  "id": "org.r-freebsd.Example",
  "name": "Example",
  "version": "1.0",
  "summary": "An example application",
  "runtime": {"release": "15.1-RELEASE", "architecture": "amd64"},
  "command": "/app/example",
  "license_file": "LICENSE",
  "permissions": {
    "network": false,
    "filesystem": [],
    "devices": ["inherited-terminal"]
  }
}
```

The command is a regular executable with an absolute path inside the jail. The
license is a regular file with an image-relative path. Those paths cannot have
symlink ancestors. `runtime_package_manifest` can optionally name a regular
image-relative file recording packaged dependencies and their provenance.
Architecture must match `uname -m` exactly. A bundle built on a RELEASE or STABLE
system runs on that release and on later releases of the same major version;
patch levels such as `-p8` are ignored. For example, a `15.1-RELEASE` bundle runs
on `15.1-RELEASE-p8` and `15.2-RELEASE`, but not on 15.0 or 16.0. A STABLE bundle
needs a STABLE host or a later minor release. CURRENT and other prerelease
builds have no stable kernel ABI and require an exact `uname -r` match.

Only regular files, directories, and symlinks that stay within the jail's path
namespace are supported. Hard links, devices, FIFOs, duplicate normalized paths,
parent traversal, symlink ancestors, and reserved root `.fba-*` paths
are rejected. Command and license files are required. Limits are 64 KiB for the
manifest, 100,000 entries, and 1 GiB each for compressed bundle bytes and total
declared entry sizes. Archive ownership is replaced with root ownership; setuid,
setgid, sticky, and group/other write bits are stripped. The runtime creates the
writable app home separately, so do not rely on writable image directories.

JSON string fields must not contain control characters or embedded NULs.
Duplicate keys are rejected and UCL include macros are disabled. The existing
libucl parser also accepts its configuration syntax; authors should emit JSON
for interoperability. Network permission must be an explicit boolean. A true
value requests Internet access. See [NETWORK.md](NETWORK.md) for stock FreeBSD
and managed PF requirements.
Host filesystem grants remain unsupported. Accepted device permissions are
`inherited-terminal`, `nested-x11`, `wayland`, `gpu`, `audio-playback`,
`audio-record`, and `camera`. `wayland` and `nested-x11` are mutually exclusive.
Both use the ordinary-user graphical launcher; Wayland is preferred.
Public desktop permissions are `file-open`, `file-save`, `notifications`, and
`accessibility`. Set these as booleans in the optional `permissions.desktop`
object. They default to false and
require a graphical transport. Unknown keys and malformed values are rejected.
See [DESKTOP.md](DESKTOP.md) for the exact capabilities and consent protocol.

The app receives private display/bus sockets only; no host display cookie,
compositor control socket or unrestricted session/system bus is granted.
GPU and media permissions expose only approved character nodes already accessible
to the caller. All contents below `dev/` are reserved for runtime-created nodes;
a bundle may contain an empty `dev` directory. Legacy X11 recipes retain their
private `/.fba-x11` alias. Wayland recipes use `/.fba-session` without X11 sockets.

From the directory containing `image/`, bundle it without privileges:

```sh
tar -czf example.fba -C image .
fba info ./example.fba
```

The output must be outside the input image. Ordinary tar may preserve hard links;
ensure the source tree contains independent regular files where required.
Inspect the image's dynamic loader and shared library dependencies on the target
FreeBSD system. Keep package construction separate from running package scripts
on the host; use an isolated build environment for dependency assembly.

## Publisher signatures

FBA uses detached raw Ed25519 signatures and PEM public keys through base
OpenSSL. Generate and retain the private key outside the image and repository:

```sh
umask 077
openssl genpkey -algorithm Ed25519 -out publisher-private.pem
openssl pkey -in publisher-private.pem -pubout -out publisher-public.pem
openssl pkeyutl -sign -rawin -inkey publisher-private.pem \
  -in example.fba -out example.fba.sig
```

The detached signature is exactly 64 bytes and covers the complete compressed
bundle bytes. An administrator installs only the public key as, for example,
`/usr/local/etc/fba/keys/publisher.pem`, owned by root and readable but not
writable by ordinary users. Check the key fingerprint through an independent
trusted channel before installation. FBA neither downloads nor enrolls keys.

```sh
fba verify --key publisher --signature example.fba.sig example.fba
```

Publisher names contain at most 64 ASCII letters, digits, underscores, or
hyphens. Updates pin the registered key name; administrators control the key
material and rotation. Removing a key prevents new verified installs/updates;
it does not revoke previously installed images. There is not yet a signed
repository index, freshness policy, namespace delegation, revocation protocol,
or automatic download/update service. A trusted signature authenticates the
publisher, not the safety of the application.
