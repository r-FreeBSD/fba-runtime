# Security model and qualification limits

FBA is an experimental shared-kernel application runtime. Successful builds and
VM checks establish particular boundaries, not production sandbox assurance.
Use trusted test applications in a disposable environment. Report a suspected boundary failure privately to repository
maintainers before publishing exploit details or sensitive user data.

## Protected boundaries

The app starts as the authenticated ordinary user inside a jail, never as root.
Its image is root-owned and read-only in normal operation; persistent data has a
separate per-user mount. The host's home, source tree, filesystem, display sockets,
secret service, unrestricted buses and compositor controls are not mounted.
Inherited extra descriptors are closed. Each jailed process and its descendants
can open at most 4,096 descriptors per process, subject to lower inherited limits. Core dumps are disabled for the jailed
app and desktop brokers. Same-UID host processes cannot be signaled or ptraced
from the jail. Private device rules hide unapproved current and hotplug nodes.

Archives/manifests are treated as hostile input. Authentication, validation and
extraction use the same private snapshot; source replacement cannot change the
validated bytes. Publisher-pinned updates retain a previous revision, while
update/rollback/uninstall retain user data. Native authorization accepts an
installed app ID and authenticated identity, not arbitrary commands or user
substitution. The ordinary `fba-session-child` supervisor refuses privileged or
mismatched real/effective credentials and is not a privileged command executor.

Network-off apps have an empty VNET. On stock FreeBSD, a private TAP and
unprivileged process provide IPv4 egress with ordinary host sockets. With
active PF, egress requires administrator-provisioned hooks and forwarding.
Both paths expose outbound public IPv4 plus scoped DNS and deny
host/private/IPv6 access. FBA adds no pass rules: host policy authorizes traffic
and owns state creation. A non-quick hook, default deny and interface-bound host
states are required; incompatible policies fail closed without being rewritten.
Runtime changes only its child anchor, new epair and states within its exclusively
leased guest address, preserving unrelated host policy and states. See NETWORK.md
for prerequisites and recovery; never flush the host firewall to recover FBA.
Unsupported quick-hook and floating-state configurations are refused; do not rely on older firewall-preservation claims.

Desktop capabilities use a private Wayland compositor, filtered D-Bus/AT-SPI and
explicit read-only opening and per-use Save As consent. Device grants preserve
caller access and restrict audio direction with root-owned private nodes.
See DESKTOP.md for exact contracts.
Administrative installation/update approves static permissions; per-use consent
applies to file opening and saving, not direct device access.

AppJail runs with FBA-owned configuration and a template without image exec
hooks. FBA verifies kernel jail restrictions before launch, supervises backend
process trees and refuses stale sessions or mounted-image deletion. The private
backend neither adopts host AppJail configuration nor manages its firewall.
See [BACKEND.md](BACKEND.md) for ownership and recovery.

## Trusted components and residual exposure

The FreeBSD kernel, jail/devfs/nullfs/PF implementations, AppJail, root administrator,
installed runtime, native authentication, host desktop/compositor, proxies,
chooser and assistive technology are trusted. A compromised broker or kernel
driver can invalidate isolation. Shared host UID does not protect against a
compromised host application of that user; host applications and root can inspect
or alter user-owned state/session directories. The design protects the host from
the jailed app, not the app from the host. Apps can alter their own state and
exchange data through any explicitly granted capabilities.

GPU/audio/camera grants expose kernel driver ioctls and can reveal sensitive data.
Read/write mode direction limits OSS access; it does not filter every ioctl or
provide stream-level consent, exclusivity or driver hardening. Camera permission
is a coarse capture capability. Internet permission permits exfiltration of data
the app can read. Accessibility intentionally allows assistive clients to inspect
and control this app. Legacy X11 has a broader protocol surface than Wayland.
Even Wayland is a parser/driver boundary requiring ongoing maintenance and review.

The FBA-specific brokers do not provide a complete standard portal suite.
Save As creates new files only, with bounded uploads and no folder grants; see
[SAVE-AS.md](SAVE-AS.md) for interruption and durability limits. Revocation of open
read descriptors, overwriting, clipboard, screencast and PipeWire mediation remain.
Selected files can change after opening. App images and pinned CA bundles need rebuilding
for security updates. Permission increases on update require administrator review;
there is no graphical permission-diff approval interface yet.
