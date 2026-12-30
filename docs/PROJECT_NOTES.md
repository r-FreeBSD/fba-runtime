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

The current useful milestone is a trusted local CLI bundle lifecycle. Users are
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
[x11appjail](https://github.com/DtxdF/x11appjail) ecosystem. Investigate reuse and
interoperability for jail/runtime and desktop transport before implementing
another general jail manager. FBA's proposed contract centers on signed app
bundles, scoped permissions, app data, lifecycle, and desktop mediation.

## Acceptance and remaining work

| Capability | Current evidence / release gate |
| --- | --- |
| Local authenticated bundle lifecycle | Native VM tests: verify, install, update with publisher pinning, rollback, uninstall, retained state |
| Host-safe default launch | Native VM: empty VNET, ordinary UID, restricted inherited descriptors, protected image; network requests refused |
| Narrow ordinary-user authorization | Native doas helper tested with a temporary test-only nopass policy, denial without policy, spoofed identity and extra-argument rejection |
| Interrupted operations | Snapshot replacement, invalid update, concurrent-operation denial, SIGTERM teardown tested; add deterministic interruption injection and power-loss testing |
| Package trust and distribution | Local public-key trust implemented; signed catalogs, HTTPS transport, freshness/rollback protection, key rotation/revocation and publisher namespace policy remain |
| Managed runtimes and SDK | Define ABI/support policy, broaden IDs, build runtime images from native packages, preserve provenance, pin versions, share immutable runtime storage, handle dependencies and garbage collection |
| Host networking | Replace former global PF setup with an administrator-provisioned scoped backend; validate DNS, IPv4/IPv6, private-network policy, concurrent apps and cleanup without replacing host rules |
| Per-user storage | Private persistent home implemented; add quotas, backup/export and explicit data removal; test app schema migrations and rollback compatibility |
| Resource isolation | Add supported process/memory/CPU/storage limits and adversarial tests; shared kernel and same host UID remain part of the threat model |
| Desktop launch and metadata | Add .desktop/AppStream integration, icons, MIME handling and an ordinary-user frontend using a scoped helper |
| Portals and session transport | Explicit file chooser/document grants, filtered D-Bus, clipboard/notification handling, Wayland/X11 transport; never expose the entire session bus or unrestricted X socket as a sandbox claim |
| Devices and media | Explicit audio, GPU, camera, printing and input grants; per-device devfs policy and target hardware acceptance |
| Native host package | Native VM: ordinary-user build/package creation, root-owned package files, pkg install/use/delete; retain host package upgrade, policy preservation, supported-version matrix, and signed release provenance as gates |
| Supported BSD desktops | Test FreeBSD desktop sessions and GhostBSD independently; other BSDs need separate backend work |
| Release qualification | Repeat CI on the exact revision, broader app fixtures, fuzz/archive limits, recovery, independent security review, GUI accessibility and signed artifact provenance |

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
