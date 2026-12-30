# AppJail backend validation — FBA 0.4.0

> Firewall-policy preservation claims in this historical record are superseded by
> [FIREWALL-VALIDATION.md](FIREWALL-VALIDATION.md). Runtime 0.4.0 could bypass a
> host egress deny through floating PF states; unchanged rule bytes were insufficient.

Native target: FreeBSD 15.1-RELEASE amd64 in the disposable
`freebsd-app-fba-test` VM, with the FreeBSD `appjail-5.11.0` package,
Clang 19.1.7 and Rust 1.98.1. FBA's Hello World bundle remains **0.3.0**, with
exactly the same bytes used before the backend migration. No app format,
permission, data-directory or update-history conversion was required.

## Checks

- Strict C compilation with `-Wall -Wextra -Wpedantic -Werror` and Clang static
  analysis passed. The complete native suite passed 21 runtime, 11 SDK/frontend
  and 6 broker tests. Three unchanged Rust sample tests also passed. The earlier
  PF-disabled run passed all applicable checks and refused internet launch;
  only its explicitly provisioned-network test was skipped.
- Existing tests exercised signed/publisher-pinned installation and updates,
  rollback, data retention, ordinary-user authorization, closed descriptors,
  hidden host files/processes, empty offline VNET, denied extra devices, directional
  audio and cancellation through AppJail. Existing bundles worked unchanged.
- New regressions checked missing-backend refusal; hostile caller AppJail prefix,
  hook/network overrides and unchanged host config; stale-session preservation;
  rejection of uninstall while an image is mounted elsewhere; and interrupted
  AppJail setup killing/reaping its child tree and restoring mounts/interfaces/
  devfs metadata. No fallback backend or broader authorization was added.
- A separate real AppJail jail, `host_backend_canary`, stayed running with its
  original path/JID/VNET while FBA's network checks ran. Root PF filter/NAT rules,
  the persistent canary table, `/etc/pf.conf`, host AppJail config, a live unrelated
  SSH state, forwarding, interfaces and devfs rulesets were compared unchanged.
- Public IPv4/DNS and certificate-verified HTTPS worked. Host/private/metadata
  and IPv6 access were denied. FBA changed only its child PF anchor, labelled
  states and owned epair, with no AppJail NAT/bridge/firewall hooks.
- Cold-boot testing found that the atomic epair ioctl needs `if_epair` loaded.
  Internet launch now loads that one base driver as needed, without loading or
  enabling PF. It still requires administrator-provisioned PF hooks/forwarding.
- Network teardown exercised a FreeBSD dying-VNET root reference. Once no live
  jail or child mount remains, only the owned nullfs image alias may be forcibly
  unmounted. Source images and user state remain intact. No user-data or device
  mount is forcibly detached.

## Desktop demonstration

The existing Hello World 0.3.0 image launched as UID 1001 with its saved greeting
count intact. Its kernel jail path was under FBA's private AppJail directory,
with a new VNET, `enforce_statfs=2` and denied mount/raw-socket privileges.
The app used native Wayland through nested Sway with Xwayland disabled, hosted
by the same authenticated Xvfb test desktop used for the earlier milestone.

The UI completed explicit certificate-verified HTTPS, submitted an emulated OSS
playback buffer, and displayed a synthetic document selected through the native
read-only consent chooser. Cancellation granted no file. AT-SPI exposed the
named controls; Orca announced status. The diagnostic probe again confirmed
allowed notifications, denied host secret-service access and name ownership,
read-only accessibility settings, denied host accessibility-tree access, hidden
host files/compositor IPC and absent X11 sockets. The diagnostic was removed
from the installed image; it is absent from the distributed FBA.

Frontend SIGTERM/SIGKILL and invalid D-Bus setup were checked for owned child,
jail, image/device/state mount, epair and metadata cleanup. These tests wait for
AppJail cleanup to finish before another launch, since the operation lock remains
held during teardown. A forcibly killed privileged helper or host crash still
requires administrator recovery inspection.

## Package and provenance

The native `fba-runtime-0.4.0.pkg` was built as an ordinary user, installed over
0.3.0 and checked with `pkg check -s`. It includes AppJail dependency metadata,
private prefix links/config/template and backend documentation, without installing
a doas rule or changing host AppJail configuration. Exact source and artifact
hashes and coexistence snapshots are in
[evidence/backend-validation.json](evidence/backend-validation.json); native
regression output is in [evidence/backend-native-tests.log](evidence/backend-native-tests.log).
Local ignored `dist/` contains the package and real desktop captures.

Temporary test authorization, private desktop credentials and the separately
provisioned firewall fixture were removed afterwards. The original PF-disabled,
forwarding-off VM baseline was restored. The unrelated test AppJail was removed
through its own normal backend after the coexistence checks. Installed FBA app,
update history and user data were retained; the disposable VM was shut down.

Only AppJail 5.11.0 and this FreeBSD target were qualified. Hosted CI, physical
GPU/camera/audio, a native host Wayland desktop, independent security review and
production sandbox certification remain outside this validation. Earlier desktop
and platform limitations in [SECURITY.md](SECURITY.md) still apply.
