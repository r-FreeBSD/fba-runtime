# Native regression tests

Run on FreeBSD with a C compiler, libucl, libslirp 4.9 or newer, and Python 3.11 or newer:

```sh
make clean all CFLAGS="-O2 -Wall -Wextra -Wpedantic -Werror"
make test
```

Default tests validate the public `info` CLI against synthetic bundles, malformed
manifests, traversal, special entries, duplicate paths, symlink ancestors,
nonregular inputs, and a deterministic archive-source replacement regression.
The unprivileged C policy contract test rejects ambiguous state options,
unsupported host policy, and reserved-address lookalikes. Privileged cases are
skipped unless explicitly enabled. The SDK tests also run
on Linux with `python3 tests/test_build.py`; those checks do not establish
FreeBSD runtime support. They cover archive layout/repeatability, path escapes,
missing libraries, duplicate outputs, and GUI privilege/input boundaries.

Only in a disposable FreeBSD VM with console/recovery access:

```sh
pkg install appjail libucl libslirp doas python3 xephyr socat xauth
make install
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 FBA_TEST_SDK=1 make test
```

The root tests use synthetic app IDs containing the test PID and refuse existing
app/data paths. They temporarily enroll a test public key and, for helper tests,
create a nopass doas rule authorizing only `nobody` to invoke the launch helper.
They refuse to replace an existing doas configuration and remove the test rule
and key afterwards. The shipped sample rule requires authentication; this
noninteractive harness does not test a real password prompt.

Lifecycle checks cover a statically linked synthetic application, ordinary UID,
jail membership, closed inherited extra descriptors, hidden host sentinel and PF
device, protected image, unavailable host loopback, writable private home,
state retained across update/rollback/uninstall, signature failures and publisher
pinning, authorization failures/spoofing, invalid update, operation locking,
SIGTERM teardown and its grace period, two apps running together, recovery after
a killed launcher, and unchanged mounts/jails/interfaces/forwarding at completion.
Never run privileged tests on a workstation or a shared jail host.

The runtime's normal SIGINT/SIGTERM/SIGHUP cleanup differs from abrupt process
or VM death. A failed or forcibly killed test may need administrator recovery;
inspect `jls -n` and `mount -p`, remove the owned test jail, and unmount app state
before deleting any image directories. Do not blindly walk a mounted image.

The opt-in SDK integration case compiles a C source file as `nobody` through
`fba build`, checks the resulting FBA and loader, and verifies that a failed
compile preserves the previous artifact. The Rust UI has a persistence unit
test (`cargo test --locked` in `examples/hello-ui`) and separate native GUI checks.

## Resource limits

On a disposable FreeBSD VM, enable the [resource limits profile](../docs/BACKEND.md#resource-limits)
and provide active swap. Run the pressure probe and the installed Save As helper
test with:

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_RESOURCE_LIMITS=1 FBA_TEST_AUTH_HELPER=1 \
  FBA_TEST_BROKER_PRESSURE=1 python3 tests/test_runtime.py \
  RuntimeTests.test_app_resource_pressure_leaves_sibling_and_host_responsive \
  RuntimeTests.test_save_portal_jail_permission_update_and_rollback
```

The jail probe checks process and virtual-memory denial, swap reservation,
resident-memory enforcement, CPU throttling and storage quotas. It runs a timed
host write and sibling FBA launch during each pressure phase. The Save As test
uses the native protocol and ordinary-user broker with a synthetic chooser. It
checks oversized and stalled uploads, a full 64 MiB stream, broker memory growth
and recovery on the next save. The shorter upload timeout is confined to the
test broker.

The explicit internet tests below can also run with the resource limits profile
enabled. This exercises concurrent online apps, interrupted-launch recovery and
administrator PF verdicts while jail limits are active.

## Internet and device checks

On a stock disposable FreeBSD VM with IPv4 Internet access and the runtime
installed, run the zero-setup check before loading PF:

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_NETWORK_STOCK=1 python3 tests/test_runtime.py \
  RuntimeTests.test_stock_internet_and_permission_toggle
```

The check uses the native helper behind the About switch and verifies DNS and
TCP access, followed by offline and online launches. It checks that FBA leaves
PF unloaded and preserves the forwarding setting and interface list. It also stops the broker during a live session and checks
that the launcher reports the failure and removes the jail.

On a disposable VM only, after separately provisioning PF with the hooks in
`docs/NETWORK.md`, a persistent table named `fba_test_canary`, an existing host
filter rule, and IPv4 forwarding, use:

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_NETWORK=1 make test
```

These tests do not provision or replace firewall policy. They compare the root
filter/NAT rules, canary table, `/etc/pf.conf`, forwarding and interfaces before
and after public TCP/DNS access, denial of host/private/metadata and IPv6 targets,
and cancellation. The usual lifecycle test checks absent-GPU fallback, basic
devices, absence of other devices, newly attached test-disk denial, and restoration
of the pre-existing devfs ruleset list. The external network checks require
explicit opt-in. Physical DRM hardware is a separate acceptance test.

## Hello World Internet switch

The desktop CI job opens **About** from the Hello World launcher and exercises
the **Internet access** switch. It starts the sample with access off and on,
checks HTTPS from the app's jail, and compares firewall snapshots before and
after. To run it in the same disposable desktop fixture, set
`FBA_TEST_DESKTOP_INTERNET=1` alongside `FBA_TEST_DESKTOP_VM=1`.

## Desktop boundaries

The host-side `test_portal.py` checks safe selected-file opening, intermediate and
leaf symlinks, special files, replacement races, read-only FD transfer,
cancellation and peer-UID authentication. The real `getpeereid` check runs only
on FreeBSD. `test_build.py` also checks GUI metadata and narrow D-Bus policy.
Native privileged cases check same-UID host process signal/ptrace denial,
ordinary-only desktop supervision, core-dump denial and directional OSS playback
where `/dev/dsp0` exists. Host device permissions must remain unchanged.

`tests/desktop-probe` is a separate Rust diagnostic for a disposable running
sample jail. It verifies allowed notifications, hidden secret service, denied
name ownership/host accessibility tree/settings writes, hidden host files and
compositor control, and absence of X11 transport. Build as an ordinary account;
run the diagnostic with the jailed app's UID and actual environment. It must
never be included in a distributed sample FBA. Use synthetic fixture paths and a disposable account for manual checks.

Runtime dependencies for these desktop checks additionally include Sway,
xdg-dbus-proxy, py312-pygobject and GTK3. Rust sample tests (`cargo test --locked`)
check persistence and strict descriptor validation, including partial replies.

## AppJail backend

Privileged runtime tests additionally verify that FBA ignores host AppJail
configuration and caller overrides, refuses stale sessions without deleting
them, and refuses removal of an image mounted outside its installation path.
The configuration-isolation test snapshots the existing host AppJail config
and supplies a hostile caller prefix without editing that host config.
Cleanup includes FBA-owned AppJail image mounts and ephemeral metadata.

## Authoritative host-policy regression

`FBA_TEST_FIREWALL_POLICY=1` is a separate **destructive test-fixture opt-in**,
for a disposable VM with console access only. Unlike `FBA_TEST_NETWORK`, this test
reloads several synthetic root policies. It refuses to proceed unless `pfctl -sr`
is exactly the canonical form of this marked fixture and the only root NAT rule
is `nat-anchor "fba/*"`:

```pf
nat-anchor "fba/*"
table <fba_test_canary> persist { 192.0.2.123 }
block all
anchor "fba/*"
pass all keep state (if-bound) label "fba-policy-test-only"
```

Enable PF/IPv4 forwarding separately and connect over a new tracked SSH session
before running it. Do not substitute this fixture for a workstation policy.

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_NETWORK=1 FBA_TEST_FIREWALL_POLICY=1 \
FBA_TEST_AUTH_HELPER=1 FBA_TEST_SDK=1 make test
```

The matrix compares host and app TCP connects and actual UDP DNS replies under
allowed traffic, outbound TCP/DNS blocks, a nested outbound block, an ingress
block after the FBA hook, and default deny. It checks refusal of floating states,
legacy quick hooks, nested floating passes, skipped FBA interfaces and existing
reserved-address states. A seeded stale state must survive refusal unchanged.
App exit must leave no original/reply/pre-NAT guest states, child filter/NAT rules
or private table. Host rules (normalizing only the owned FBA anchor body), live
unrelated SSH state IDs, canary table, interfaces, forwarding, devfs rulesets and
disk policy must remain unchanged. The marked baseline is restored in `finally`.
Test traffic requires reachable `1.1.1.1:443` and a usable host IPv4 DNS resolver.

## Language samples

The four tests in `test_languages.py` build the actual repository examples as
`nobody` in a private writable directory, install synthetic PID-scoped variants,
and run as that ordinary account. Explicit opt-in requires a disposable FreeBSD
VM and the installed runtime/SDK:

```sh
pkg install zig015 go openjdk21 libobjc2
FBA_TEST_PRIVILEGED=1 FBA_TEST_LANGUAGES=1 python3 tests/test_languages.py
```

With PF unloaded, the tests verify offline execution, hidden host canary/PF,
per-app counter persistence, ordinary UID/jail membership, caller environment
spoofing resistance, granted stock Internet access, permission revocation,
rollback to the granted revision and retained data after uninstall. They also
check that PF stays unloaded. Missing requested
toolchains fail the test rather than silently skipping a language.

To test granted networking with active PF, separately provision the strict
`docs/NETWORK.md` contract and `fba_test_canary` table in a disposable VM. Use a
tracked SSH session, then run:

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_LANGUAGES=1 FBA_TEST_LANGUAGE_NETWORK=1 \
  python3 tests/test_languages.py
```

These tests **never load or reload firewall policy**. They compare each app's
actual TCP result with a host probe, check offline/revoked access stays denied,
and exercise rollback back to the granted revision. Run this mode under both a
qualified allow policy and an administrator-owned egress deny for
`1.1.1.1:443`; the app must follow that host verdict in both cases. Root filter/NAT,
canary table, unrelated tracked SSH state IDs, disk policy, mounts, jails, interfaces,
forwarding and devfs rulesets must remain unchanged. Owned rules/NAT/tables and
original/pre-NAT guest states must be gone after each network run.

`make test` includes the language suite; it skips by default until explicitly
enabled. The FreeBSD CI job installs the toolchains and enables offline language
tests, leaving network policy provisioning opt-in. Authored CI alone does not establish a successful run. Samples are console examples, not GUI/toolkit
qualification.

## Repeat installation and staging

`test_install.py` runs actual FreeBSD `make install` calls against a private,
simulated host prefix and staging tree. It needs a compiled `fba`; it does not
need to install anything on the real host. When the test runner is root it drops
the install commands to `nobody`, so the read-only configuration regression is
still exercised without root write privileges. Native ordinary-user execution is
also supported. Non-FreeBSD systems skip these platform-specific checks.

The tests repeat staging three times, verify safe replacement of the 0444
configuration, and compare the entire simulated host tree (including modes,
owners, timestamps and link targets) to detect writes outside `DESTDIR`.
Configuration symlinks to an outside file are replaced safely; directory targets
are refused and left untouched. Rendering temporaries must be removed.

## Reusable packaging Action

`test_action.py` runs without privileges on Linux or FreeBSD. It checks recipe
containment, safe package names and library paths, reserved/symlinked output
paths, and staging the Action from its own source tree without recursion.
`tools/fba-action.py vm` is separately exercised in a disposable native VM,
including ordinary-user Go and Java builds. Do not run that VM setup mode on a
workstation: it installs compiler packages and creates a dedicated build account.

The example workflow `.github/workflows/package-fba.yml` uses the repository-root
Action to package the Go sample and upload an unsigned artifact. Native helper checks do not establish hosted wrapper success.

## Standard XDG FileChooser

`make test` runs `test_xdg_portal.py` with an isolated D-Bus daemon and
synthetic chooser decisions. It checks the standard request handle and
response, URI exports, cancellation, sender isolation, file size limits,
rejection of unsupported writable operations, read-only appearance settings,
and the existing notification and accessibility boundaries.

On a disposable FreeBSD VM with the runtime package, GTK 3, pkgconf, Xvfb and
xdotool installed, run `FBA_TEST_XDG_VM=1 sh tests/xdg-desktop.sh` as root.
It builds a small GTK application as an ordinary user, opens the standard
chooser through the installed FBA launcher, approves a synthetic document,
and verifies that the app reads the returned session URI. It compares the
firewall policy before and after the test.

For SaveFile and persistent writable documents, provision the writable profile
from the [desktop guide](../docs/DESKTOP.md#standard-savefile-and-writable-documents)
inside the disposable guest, then run:

```sh
FBA_TEST_XDG_VM=1 FBA_TEST_XDG_WRITABLE=1 sh tests/xdg-desktop.sh
```

The GTK fixture writes the approved host file, reopens and updates it on
relaunch, edits a separately approved existing file, checks a sibling file
and file mode, and verifies denial after a permission change and reinstall.

## Save As portal

`make test` includes `test_save_portal.py`, with ordinary-user socket tests for
create-only atomic saves, exact binary content/mode, cancellation, disconnection,
commit validation, size/deadline limits, untrusted paths/ACLs, destination races,
I/O failure and cleanup. FreeBSD runs use real `getpeereid`; non-FreeBSD tests
mock only that credential API. Chooser results are synthetic in these tests.

With `FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1`, `test_runtime.py` also launches
a static C Save As client through the installed helper inside a real FBA jail,
with an ordinary-user test broker. It verifies successful saving, missing access
after a permission-revoking update, rollback restoration, hidden host folders,
mode/ownership and unchanged mounts/jails/interfaces/devfs/forwarding/PF baseline.
The test stubs its graphical socket and chooser; it does not install a test
consent bypass into the product. It requires no network/PF fixture.

The Rust Hello World client's tests check that it sends no content before
consent and waits for a successful save acknowledgement. Run them with
`cargo test --locked --manifest-path examples/hello-ui/Cargo.toml`.
See [Save As](../docs/SAVE-AS.md).
