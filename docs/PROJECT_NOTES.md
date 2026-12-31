# Product scope and completion gates

## Outcome

Provide a FreeBSD application distribution and sandboxing platform with the
user benefits of Flatpak: discover and install an authenticated app, launch it
as an ordinary user, grant narrow access to desktop resources, keep app data,
update safely, and recover a previous version. Source and binary compatibility
with Linux Flatpak are not required.

FreeBSD is the first backend; GhostBSD needs separate desktop validation.
NetBSD and OpenBSD need their own isolation implementations. A family name does
not establish compatible jail, graphics, authorization, or packaging APIs.

The current useful milestone is a source-to-FBA SDK, trusted local bundle
lifecycle, and a native Rust Hello World UI demonstration, plus Zig/Go/Java/Objective-C console samples. Users are
app authors, administrators provisioning images and publisher keys, and ordinary
accounts running installed apps. Inputs are untrusted archives, manifests,
signatures, arguments, and caller environments. Protect host files, credentials,
network policy, other applications, per-user state, and installed images.

## Engineering responsibilities

Apply the template's [Unix engineer](https://github.com/r-FreeBSD/freebsd-app-template/blob/main/.agents/roles/unix-engineer.md)
and [Unix application engineer](https://github.com/r-FreeBSD/freebsd-app-template/blob/main/.agents/roles/unix-application-engineer.md)
roles. Use the kernel role to review jail/device boundaries. Existing FreeBSD
jails, libjail, nullfs, credential APIs, OpenSSL, and native authorization are
sufficient for this milestone; no new kernel module or assembly is justified.
These are engineering responsibilities, not delegated agents.

Related work reviewed includes FreeBSD pkg and the existing
[AppJail](https://github.com/DtxdF/AppJail) and
[x11appjail](https://github.com/DtxdF/x11appjail) ecosystem. FBA now uses AppJail for its isolated jail lifecycle backend; host AppJail
configuration and networking are not adopted. Desktop mediation remains FBA-owned. FBA's proposed contract centers on signed app
bundles, scoped permissions, app data, lifecycle, and desktop mediation.

## Acceptance and remaining work

| Capability | Current evidence / release gate |
| --- | --- |
| Local authenticated bundle lifecycle | Native VM tests: verify, install, update with publisher pinning, rollback, uninstall, retained state |
| Host-safe default launch | Native VM: empty VNET, ordinary UID, restricted inherited descriptors, protected image; network off by default; internet-enabled launches require scoped host provisioning |
| Narrow ordinary-user authorization | Native doas helper tested with a temporary test-only nopass policy, denial without policy, spoofed identity and extra-argument rejection |
| Interrupted operations | Snapshot replacement, invalid update, concurrent-operation denial, SIGTERM teardown tested; add deterministic interruption injection and power-loss testing |
| Package trust and distribution | Local public-key trust implemented; signed catalogs, HTTPS transport, freshness/rollback protection, key rotation/revocation and publisher namespace policy remain |
| Build SDK and samples | Native compiler orchestration, ELF dependencies/notices and explicit runtime resource trees. Rust/egui UI plus documented Zig, Go, Java and Objective-C console recipes; see LANGUAGE-VALIDATION.md for native permission/policy qualification |
| Managed runtimes | Define ABI/support policy, broaden IDs, share immutable runtime storage, handle dependencies and garbage collection |
| Host networking | Deny-only PF child anchors and epairs; host default/ingress/egress denies authoritative under the strict NETWORK.md contract. Old quick/floating integrations refused. See FIREWALL-VALIDATION.md; IPv6, concurrent networks and broader host policies remain |
| Per-user storage | Private persistent home implemented; add quotas, backup/export and explicit data removal; test app schema migrations and rollback compatibility |
| Resource isolation | Add supported process/memory/CPU/storage limits and adversarial tests; shared kernel and same host UID remain part of the threat model |
| Desktop launch and metadata | Ordinary-user isolated Wayland compositor implemented; legacy nested X11 retained. Native VM demo captured. .desktop/AppStream integration, icons and MIME handling remain |
| Portals and session transport | Read-only file consent, create-only Save As, filtered notifications/AT-SPI and isolated Wayland implemented; see SAVE-AS-VALIDATION.md for current save evidence; full XDG portals, overwrite/URI, clipboard and PipeWire mediation remain |
| Devices and media | Caller-accessible DRM/OSS/video nodes with directional audio permissions implemented; emulated playback/microphone denial tested. Physical GPU/camera/audio qualification and printing/input mediation remain |
| Native host package | Native VM: ordinary-user build/package creation, root-owned package files, pkg install/use/delete; retain host package upgrade, policy preservation, supported-version matrix, and signed release provenance as gates |
| Supported BSD desktops | Test FreeBSD desktop sessions and GhostBSD independently; other BSDs need separate backend work |
| Release qualification | Repeat CI on the exact revision, broader app fixtures, fuzz/archive limits, recovery, independent security review, broader accessibility coverage and signed release provenance |

## FreeBSD production release checklist

The first production scope is trusted publishers on a declared FreeBSD release
and architecture. Keep networking off by default and require existing
administrator-provisioned PF policy for internet grants.

1. **P0 · Contain resource exhaustion.**
   - [x] Cap each jailed process at 4,096 open descriptors while preserving lower
     inherited limits. The hard limit also applies to descendants.
   - [ ] Enforce aggregate process, memory and CPU budgets per jail and disk
     budgets per app. Verify exhaustion and cleanup in one jail while a second
     app and host workload remain responsive. Include host brokers in the review.
2. **P0 · Recover safely from interruptions.**
   - [x] Refuse to publish an extracted image when archive finalization fails,
     and check for cancellation while copying file contents.
   - [ ] Exercise interrupted install, update, rollback and privileged-helper
     termination at each publication step. Test reboot and power-loss recovery.
     Keep the selected revision, previous revision and app data usable, and
     verify cleanup targets only resources owned by the affected app.
3. **P0 · Qualify the security and firewall boundaries.**
   - [ ] Independently review the privileged helper, archive handling, IPC,
     device grants and desktop brokers. Fuzz malformed inputs in disposable
     fixtures and close or document findings.
   - [ ] Run concurrent network-off and internet-enabled apps against supported
     PF policies. Compare host rules, unrelated states, forwarding and shared
     AppJail configuration before and after success, denial and teardown.
4. **P0 · Establish a supported release and update path.**
   - [ ] Publish signed packages and an authenticated catalog with freshness,
     publisher key rotation and revocation. Verify install, update, rollback
     and recovery across supported host package and FreeBSD patch upgrades.
     Document how runtime libraries and trust stores get security fixes.
5. **P1 · Qualify advertised desktop and hardware features.**
   - [ ] Validate native Wayland sessions, keyboard access and screen-reader
     workflows. Qualify each advertised GPU, audio and camera class on real
     hardware. Record Oqelith compute and window rendering separately.
   - [ ] Provide desktop discovery, visible permission changes and the portal
     coverage needed by the supported apps. Track broader BSDs separately.

Checked items are implemented slices. A release gate closes after the relevant
native tests pass and the evidence is recorded for the advertised scope.

## Design constraints

- Keep the existing C runtime; do not introduce a second implementation.
- Authenticate the same private archive snapshot that is validated and extracted.
- Use ordinary credentials before executing any image-supplied code, including
  its dynamic loader. Resolve supplementary groups on the host before jail entry.
- Keep image revisions root-owned and app state separate. Runtime-controlled
  mount-source parents prevent user-controlled path replacement during privileged
  mounting. Each user's state remains user-owned and mode 0700.
- Never replace global firewall rules or enable forwarding as a launch side effect.
- Preserve prior images and user state on failure. Revision selection is atomic
  for process interruption; full power-loss durability is not yet demonstrated.
- Do not recursively remove an app with a live image mount or surviving jail.
- Keep root authorization narrowly scoped; helper input is one installed app ID,
  and the launch identity comes from native doas authorization.
- Keep CLI output and errors inspectable. Document limits rather than claiming
  production readiness from successful smoke tests.
