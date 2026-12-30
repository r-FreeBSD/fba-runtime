# Building a bundle

An FBA v1 bundle is a tar archive, optionally gzip-compressed. It contains its
own application, loader, libraries, data, license notices, and root
`manifest.json`. Dependencies must exist inside the image; host libraries are
not mounted into it. There is no Linux compatibility layer.

Create the image on the intended FreeBSD release and architecture. Retain the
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
Release and architecture must match `uname -r` and `uname -m` exactly.

Only regular files, directories, and symlinks that stay within the jail's path
namespace are supported. Hard links, devices, FIFOs, duplicate normalized paths,
parent traversal, symlink ancestors, and the reserved `.fba-state` mountpoint
are rejected. Command and license files are required. Limits are 64 KiB for the
manifest, 100,000 entries, and 1 GiB each for compressed bundle bytes and total
declared entry sizes. Archive ownership is replaced with root ownership; setuid,
setgid, sticky, and group/other write bits are stripped. The runtime creates the
writable app home separately, so do not rely on writable image directories.

JSON string fields must not contain control characters or embedded NULs.
Duplicate keys are rejected and UCL include macros are disabled. The existing
libucl parser also accepts its configuration syntax; authors should emit JSON
for interoperability. Network permission must be an explicit boolean, but a
true value currently prevents launch. Host filesystem grants and devices other
than the inherited terminal are unsupported.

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
