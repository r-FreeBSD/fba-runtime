# Native desktop validation — 0.3.0

Checked on 2026-12-30 in the disposable `freebsd-app-fba-test` VM:
FreeBSD 15.1-RELEASE amd64, Clang 19.1.7, Rust 1.98.1, eframe/egui 0.34.3,
Sway 1.12, xdg-dbus-proxy 0.1.9 and Orca 47.5_2. The GUI ran as UID 1001.
The parent display was an authenticated Xvfb X11 test session; the jailed sample
used native Wayland through an isolated nested Sway compositor with Xwayland off.
This does not qualify a physical GPU or a native host Wayland desktop.

## Automated native checks

Strict C compilation (`-Wall -Wextra -Wpedantic -Werror`) and Clang static analysis
passed without diagnostics. The complete opt-in suite passed **35 Python tests**:
18 runtime, 11 SDK/frontend and 6 file-broker tests, without skips. Three locked
Rust sample tests passed: persistence and strict descriptor/protocol validation.
The recorded Python run is [desktop-native-tests.log](evidence/desktop-native-tests.log).

The suite covers malformed desktop permissions, mutually exclusive displays,
reserved dev paths, literal manifests, archive replacement, signature/publisher
pinning, lifecycle/data retention, authorization and ordinary-only supervision,
core-dump denial, same-UID host signal/ptrace denial, readonly file descriptors,
symlink/special-file/replacement denial, peer credentials and cancellation.
OSS `/dev/dsp0` accepted playback while read/microphone access and chmod widening
were denied; host node ownership/modes remained unchanged. Mixers/sndstat and
unapproved devices were hidden. Newly attached unapproved test devices stayed
hidden under the private devfs rules.

Network tests used a separately provisioned disposable PF fixture, persistent
canary table and existing filter rule. Public IPv4/DNS worked; host/private,
metadata and IPv6 access were denied. Root filter/NAT rules, table, configuration,
forwarding, interfaces and devfs rulesets were compared unchanged after cleanup.
The runtime did not provision host policy. The fixture was removed afterwards,
restoring the VM's initial PF-disabled, forwarding-off state.

## Interactive and adversarial desktop checks

- The exact 0.3.0 FBA was built as an ordinary user, installed/updated and launched.
  The greeting count survived relaunch and rollback to/from 0.2.0. The older X11
  app also launched under the 0.3.0 host runtime and cleaned up on cancellation.
- The sample's explicit internet action completed certificate-verified HTTPS to
  example.com. Audio output accepted a short silent buffer; the sample reported
  playback permission, absent camera, no accessible render node and llvmpipe.
- A native host chooser displayed the requesting app ID. Selecting a synthetic
  document returned a read-only descriptor and a bounded preview. Cancelling
  returned no descriptor. Selected and unselected host paths stayed inaccessible
  by pathname inside the jail. A cross-UID client was denied by native peer
  authentication even when a synthetic socket's filesystem mode was widened.
- The separately built `tests/desktop-probe` ran as the jailed ordinary user.
  Notification capability discovery succeeded. A real synthetic host secret
  service remained hidden; calling it, owning an arbitrary bus name, walking
  the host accessibility tree and changing screen-reader settings were denied.
  The app could read screen-reader status. X11 sockets and the actual host-only
  compositor control socket were inaccessible. Diagnostic binaries were excluded
  from the distributed FBA.
- AT-SPI exposed the named window and named button/slider roles. Orca initialized
  speech, spoke focused controls, the native chooser, read-only document result
  and cancellation. Space activated greeting and close; Tab traversed internet,
  document, audio, scale and close controls in order. The 100% and 200% interfaces
  were inspected, with scrolling at 200%.
- Frontend SIGTERM, frontend SIGKILL and rejected nonlocal D-Bus setup stopped the
  owned compositor/proxies/broker/helper. Jail, mounts and epair disappeared and
  the owned devfs/PF rules were cleaned. Root firewall rules and canary survived.
  Frontend SIGKILL can leave inactive private session directories; a host crash or
  SIGKILL of the privileged helper itself still requires recovery inspection.

Native AT-SPI inspection reported an upstream AccessKit cache-object warning and
fell back to live queries; controls, focus, actions and live announcements worked.
The nested X11 host fixture also logged an output-property/config warning without
preventing native Wayland rendering. These checks do not establish every Orca
navigation mode or other screen readers/toolkits.

## Artifacts and limits

Hashes of the runtime sources, native executable, FBA, host package and actual
captures are in [desktop-validation.json](evidence/desktop-validation.json).
Local review artifacts live in ignored `dist/`; they are unsigned development
artifacts, not published releases. The host package includes the new ordinary
supervisor, brokers, dependencies and security/desktop documentation. Native
package staging and upgrade/install were checked without installing an auth rule
or changing existing app data, publisher keys or firewall policy.

Physical GPU acceleration, camera capture, hardware audio, native host Wayland,
full standard XDG portals, resource quotas and independent production security
review remain unqualified. Hosted CI and signed release publication were not run.
See [SECURITY.md](SECURITY.md) for the threat model and release gates.
