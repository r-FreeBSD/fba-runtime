# Native language sample qualification — FBA 0.4.2

> The previously open install/staging findings were fixed in 0.4.3. See
> [INSTALL-VALIDATION.md](INSTALL-VALIDATION.md) for the follow-up qualification.

The repository includes Zig, Go, Java and Objective-C console sources, build
scripts, FBA recipes, MIT application licenses and per-language walkthroughs.
Start with [examples/languages/README.md](../examples/languages/README.md).
The Rust/egui sample remains the separately qualified graphical example.

## Target and scope

Native target: FreeBSD 15.1-RELEASE amd64, AppJail 5.11.0. Build tools were
installed from FreeBSD packages in the disposable VM:

| Sample | Toolchain/runtime |
| --- | --- |
| Zig | zig015 0.15.2, libc interop |
| Go | Go 1.26.12, CGO disabled |
| Java | OpenJDK 21.0.13.1+2.1_1, native C launcher |
| Objective-C | base Clang 19.1.7, libobjc2 2.3 |

The sample source compiles as an ordinary account. Integration cases build and
run as `nobody` (UID 65534), using private PID-scoped app IDs and per-app state.
Java's launcher checks kernel UID/jail status immediately before `exec` of the
bundled JVM; Java then exercises its own networking and file APIs. Zig and
Objective-C call a shared FreeBSD C API probe; Objective-C class-method dispatch
is also exercised. Go uses its native standard library and FreeBSD syscalls.

## Acceptance checks

The tests build the actual checked-in recipes and inspect their default denied
permissions and license/runtime contents. They verify:

- ordinary UID and jail membership, hidden host canary/PF device, and private state;
- network off despite a caller-supplied `FBA_NETWORK=internet` environment value;
- repeated launches retain the counter without sharing it between sample apps;
- an administrator-approved update grants internet only under supported host PF;
- a later update revokes it, and rollback restores the previous declared grant;
- host egress denial remains effective even when an app has internet permission;
- missing PF/forwarding provisioning refuses an internet-enabled launch;
- uninstall retains data and removes only the test app's image;
- owned rules, NAT, tables, epairs, states, mounts and jail metadata are cleaned;
- host rules/NAT, canary table, disk policy, forwarding, interfaces, devfs rulesets
  and unrelated tracked SSH state IDs are preserved.

`tests/test_languages.py` never provisions or reloads host firewall policy.
The separate disposable native qualification fixture runs it under an allow
policy and a quick outbound TCP deny for `1.1.1.1:443`, then restores the VM's
original PF-unloaded/forwarding-off state. No production workstation policy is
changed. Exact results, sample/runtime hashes and cleanup observations are in
[evidence/language-validation.json](evidence/language-validation.json).

The SDK changes are limited to recursively copying declared runtime resources,
inspecting their ELF dependencies without duplicating identical declared library
files, and recognizing FreeBSD's static Go ELF diagnostic. Regression tests
cover runtime file aliases, escaping/directory aliases, special files, unresolved
dependencies, duplicate destinations and unexpected inspection errors. No jail,
authorization or PF implementation was changed.

## Limits

These are console language/runtime qualification tests, not Zig/Go/Java/GNUstep
GUI toolkit, accessibility, JIT stress, physical GPU or production sandbox
certification. Apple Cocoa/UIKit frameworks are not bundled or made portable.
Java includes the OpenJDK runtime library/module tree rather than an optimized
shared runtime; its FBA is much larger than the native samples. Java applications
requiring procfs or other facilities remain unqualified; no host procfs/fdescfs
mount is introduced. Runtime updates require rebuilding the bundle.

The CI job is configured to install the toolchains and run offline language tests;
that configuration is not evidence of a hosted run. Internet acceptance remains
an explicitly provisioned disposable test. Artifacts are unsigned local
development bundles and require the exact FreeBSD release/architecture. The two
previously documented repeated-install/staging Makefile findings are separate
and remain open; package creation uses fresh staging. Nothing was pushed or
published as part of this local qualification.
