# Package Imagine with local image generation

Imagine can generate an image through the host's Oqelith service and save a PNG
through a user-approved host dialog. The default FBA grants **image generation**,
**Wayland**, **Save As** and **accessibility**. Networking and host folders remain
disabled. Computation is CPU-only unless you separately grant **GPU** access.

Follow [image setup and permissions](../../docs/IMAGE-GENERATION.md) for the
required Oqelith daemon/worker, separately installed models, optional GPU recipe
and failure handling. See [current native evidence](../../docs/IMAGE-GENERATION-VALIDATION.md).
The earlier [gallery/export record](../../docs/IMAGINE-VALIDATION.md) remains
available with its original calibration screenshots; those are not AI output.

![Native Imagine FBA exporting a real Oqelith-generated PNG](../../docs/images/imagine-generation/imagine-saved.png)

## Prepare a clean source checkout

The integration is supplied as `imagine-fba.patch` against Imagine commit
`e2201f9cefac5e14292c1b85ad34a5ac2d82f653`. Use a fresh checkout/worktree so an
existing library or uncommitted source changes are not affected. Apply it with:

```sh
# In that clean Tavru-Imagine source checkout:
git am /path/to/fba-runtime/examples/imagine/imagine-fba.patch
```

Keep sibling `tavru-style` and `Oqelith` source checkouts for the path dependencies.
The qualification record lists the exact revisions. The app bundles only the MIT Oqelith client and protocol crates. The host
service must include `oqelith-image-policy.patch` against Oqelith `3f9dcbb`;
apply it in a clean Oqelith checkout with `git apply`. Its inference daemon, worker
and models stay outside the FBA.
The patch includes the Save As client/UI, Wayland/accessibility flags, compatible
style package alias, pinned lockfile, FBA recipe and license resources. The copy
of `fba.json` in this folder lets developers inspect the permission/library list;
the build uses the patched file under Imagine's `apps/desktop`.

On **FreeBSD 15.1 amd64**, install FBA runtime/SDK 0.5.0 and native build tools.
The checked build used Rust 1.98.1 and ports graphics libraries:

```sh
# Administrator, build-host tools:
pkg install rust mesa-dri mesa-libs wayland libxkbcommon
# Ordinary build account, in Tavru-Imagine:
cargo test --release --locked --manifest-path apps/desktop/Cargo.toml -j 4
fba build apps/desktop/fba.json
# Administrator, unsigned local development artifact:
fba info apps/desktop/dist/org.r-freebsd.Imagine.fba
fba install --allow-unsigned apps/desktop/dist/org.r-freebsd.Imagine.fba
# Ordinary desktop account:
fba run org.r-freebsd.Imagine
```

Use the existing host authorization policy described in [getting started](../../docs/GETTING-STARTED.md).
Do not replace doas rules or disable a firewall to run this example. The GUI and
file chooser run as the ordinary user; only the narrow jail helper is privileged.

## Try saving

Select a gallery PNG and choose **Save image as…** in the right inspector. Choose
a folder you own and a new filename ending in `.png` in the host chooser, then
press **Save new file**. The app confirms completion beside the Save button.
Cancel creates no file. An existing filename is refused and remains unchanged.
The app receives no folder access. See [Save As](../../docs/SAVE-AS.md) for the
portal's create-only, size, ACL and interrupted-save limits.

![The host chooser names the requesting Imagine FBA](../../docs/images/imagine/imagine-save-dialog.png)

## Repeat the synthetic-image check

Use a disposable test VM/account, with the runtime's root-owned data/UID parent
already initialized by a first console sample. The recorded account was
`fbatest`, UID 1001. **Before the first Imagine launch**, an administrator may
create only its new, private test state/config directory. Refuse an existing
Imagine data directory; do not replace a real gallery or change ownership of
runtime-controlled parent directories.

```sh
# Administrator in the disposable VM, after checking the parent belongs to root:
test "$(stat -f %u /var/db/fba/data/1001)" = 0 &&
test ! -e /var/db/fba/data/1001/org.r-freebsd.Imagine &&
install -d -m 0700 -o fbatest -g fbatest \
  /var/db/fba/data/1001/org.r-freebsd.Imagine \
  /var/db/fba/data/1001/org.r-freebsd.Imagine/config
pkg install py312-sqlite3
# Ordinary fbatest account, from this example folder:
python3 make-fixture.py /var/db/fba/data/1001/org.r-freebsd.Imagine/config/Imagine
fba run org.r-freebsd.Imagine
```

The helper refuses an existing output directory. It creates a new SQLite gallery
and original 640 × 400 PNG. Python's SQLite extension is a FreeBSD **test-tool**
dependency; Imagine itself bundles SQLite through Rust and needs no Python
SQLite module. Select the chart and save it under a new host filename.

As the same ordinary account, verify the exported image without modifying it:

```sh
python3 verify-export.py \
  /var/db/fba/data/1001/org.r-freebsd.Imagine/config/Imagine/images/imagine-00000000000040008000000000000001.png \
  /your/chosen/location/imagine-export.png
python3 ../../tests/test_imagine_fixture.py
```

The verifier checks PNG headers, identical bytes, ownership and mode 0600.
The fixture tests check PNG decompression/checksums and refusal to replace data.
For a real export, choose the actual source PNG in the private gallery instead
of the synthetic filename above. Back up app data before any manual cleanup.

The [native qualification record](../../docs/IMAGINE-VALIDATION.md) distinguishes
unit tests, actual GUI checks, per-app permission revocation/rollback and limits.
