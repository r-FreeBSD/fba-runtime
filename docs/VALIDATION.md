# Validation evidence

This file records the initial CLI-core milestone, commit `193784c`. For the
subsequent source-to-FBA SDK and native graphical demonstration, see
[Hello World UI validation](HELLO-UI-VALIDATION.md).

Observed on 2026-12-29 America/New_York (2026-12-30 UTC), in the disposable
`freebsd-app-fba-test` libvirt VM. These results apply to this implementation
branch, not a published release, other BSDs, or a desktop/hardware deployment.

The [native command log](evidence/freebsd-15.1-core.log) records exact source
hashes, environment, test output, and final mount/jail state.

## Environment

- FreeBSD kernel and userland: `15.1-RELEASE`, amd64,
  `releng/15.1-n283562-96841ea08dcf`, GENERIC.
- FreeBSD Clang 19.1.7; libucl 0.9.4; base OpenSSL 3.5.6;
  doas 6.4_2; test interpreter Python 3.14.11.
- Existing recoverable test VM; application networking was refused. No PF
  rules, routes, interfaces, or forwarding changes were needed for testing.
- The package repository flagged the installed test Python packages as
  vulnerable. Python is used only by this synthetic test harness and is not a
  host runtime or FBA package dependency. Use a maintained test environment for
  release qualification; this VM's dependency set is not a production baseline.

## Executed checks

```sh
make clean all CFLAGS="-O2 -Wall -Wextra -Wpedantic -Werror"
make install
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 make test PYTHON=python3.14
clang --analyze -std=gnu11 -Wall -Wextra -Wpedantic \
  -I/usr/local/include src/fba.c
```

**11 tests passed**, including the privileged lifecycle and authorization cases;
Clang static analysis completed without diagnostics after fixes. Earlier native
runs also exercised the default suite with privileged cases skipped.

The static synthetic app checks its nonzero UID, jail membership, missing extra
file descriptors, inaccessible host sentinel/PF device, protected image,
unavailable host loopback, and writable private home. A counter survives image
updates and rollback. Uninstall preserves it. Tests compare mount, jail,
interface, and forwarding state after lifecycle completion.

Other cases include traversal, hard links/devices/FIFOs, duplicate archive
entries, symlink ancestors, embedded NUL string rejection, invalid grants,
regular-file-only bundle input, literal manifest data, a deterministic
source-replacement regression, invalid updates, pinned publisher identity,
tampered/short signatures, unsafe key permissions, native authorization denial,
identity spoofing, extra helper arguments, operation lock denial, and SIGTERM
teardown of a jailed app that ignores termination signals.

The doas test uses a temporary test-only **nopass** rule for `nobody`; the
production sample requires authentication. Interactive password prompting,
PAM/desktop agent behavior, and accessibility were not exercised.

## Native package

```sh
make package
pkg info -F dist/fba-runtime-0.1.0.pkg
pkg add dist/fba-runtime-0.1.0.pkg
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 make test PYTHON=python3.14
pkg delete -y fba-runtime
```

The package was created, inspected, installed, exercised with the full suite,
and removed in the VM. A separate ordinary-user (`nobody`) compilation and
package build succeeded. Inspection of its archive confirmed root/wheel
ownership, mode 0555 executables without setuid bits, and read-only documentation,
license, and example policy. Native package metadata identified FreeBSD:15:amd64
and the expected base libraries and libucl dependency.

This is a local experimental package, not an uploaded release or a FreeBSD
Ports submission. Host package upgrades and configuration-preservation checks
are not yet established by these install/delete results.

## Limits

The archive/synthetic-app checks are regression evidence, not a security proof
or an independent sandbox audit. Jails share the host kernel. This work does
not establish resource quotas, resilience to kernel vulnerabilities, isolation
between all same-UID workloads, resistance to terminal attacks, or desktop
transport safety. No real graphical app, X11/Wayland, audio, GPU, screen reader,
or physical device was tested. App data migrations, full power-loss recovery,
SIGKILL recovery automation, concurrent apps, remote catalogs, key revocation,
and broad runtime ABI compatibility remain open gates.

Hosted Actions results must be checked against the pull request's actual head;
local VM results do not imply hosted CI passed. See
[completion gates](PROJECT_NOTES.md) for the remaining platform work.
