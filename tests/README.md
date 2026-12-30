# Native regression tests

Run on FreeBSD with a C compiler, libucl development headers, and Python 3.14:

```sh
make clean all CFLAGS="-O2 -Wall -Wextra -Wpedantic -Werror"
make test PYTHON=python3.14
```

Default tests validate the public `info` CLI against synthetic bundles, malformed
manifests, traversal, special entries, duplicate paths, symlink ancestors,
nonregular inputs, and a deterministic archive-source replacement regression.
Privileged cases are skipped unless explicitly enabled.

Only in a disposable FreeBSD VM with console/recovery access:

```sh
pkg install libucl doas python314
make install
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 make test PYTHON=python3.14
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
SIGTERM teardown, and unchanged mounts/jails/interfaces/forwarding at completion.
Never run privileged tests on a workstation or a shared jail host.

The runtime's normal SIGINT/SIGTERM/SIGHUP cleanup differs from abrupt process
or VM death. A failed or forcibly killed test may need administrator recovery;
inspect `jls -n` and `mount -p`, remove the owned test jail, and unmount app state
before deleting any image directories. Do not blindly walk a mounted image.
See [validation evidence](../docs/VALIDATION.md) for observed results.
