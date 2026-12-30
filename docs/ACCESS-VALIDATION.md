# Internet and GPU permission validation

> Firewall-policy preservation claims in this historical record are superseded by
> [FIREWALL-VALIDATION.md](FIREWALL-VALIDATION.md). Runtime 0.4.0 could bypass a
> host egress deny through floating PF states; unchanged rule bytes were insufficient.

Native local checks ran on **FreeBSD 15.1-RELEASE amd64**, on 2026-12-30 UTC,
in the disposable `freebsd-app-fba-test` VM. The source-to-FBA workflow and the
GUI were executed as `fbatest`, UID 1001. Clang was 19.1.7; Rust/Cargo was
1.98.1, with locked eframe/egui 0.34.3. The host runtime package and Hello World
manifest are version 0.2.0. These are local results, not hosted CI or publication.

## Native checks

- Strict C build with `-Wall -Wextra -Wpedantic -Werror`; Clang static analysis
  finished without diagnostics.
- Installed native package: executable and fixed authorization helper are
  root/wheel 0555 without setuid. The package includes the SDK, sample source,
  licenses and permissions/provisioning guide, and does not install host policy.
- All **14 runtime tests and 8 SDK/frontend tests passed**, including native
  doas authorization and denial, source compilation as an ordinary account,
  archive and permission validation, publisher-pinned lifecycle, rollback,
  private state, cancellation, bounded bundle snapshots, and previous-output
  preservation when compilation fails. The sample's Rust persistence test passed.
- Internet-enabled jail: real DNS resolution and public IPv4 TCP connection
  succeeded. Host gateway SSH, private-network SSH, metadata HTTP and IPv6
  internet connections were denied. An occupied child anchor was refused and
  its existing rule was retained.
- Normal and cancelled network runs left the root PF filter/NAT rules, existing
  canary table, `/etc/pf.conf`, forwarding setting and host interface list
  unchanged. Cleanup used only the app's child anchor and fresh per-run state
  label. No root image executable was used to configure the VNET.
- Device access: only null/zero/random/urandom were visible without GPU access;
  `/dev/null` was actually writable. A newly attached disposable memory disk
  stayed hidden from a running jail. Existing devfs rulesets were retained;
  the private mount and owned ruleset were removed after cancellation.
- There was no `/dev/dri` in this VM. GPU permission therefore reported
  unavailable and selected software fallback. An offline/no-GPU variant showed
  explicit denied permissions. No physical rendering or GPU compute claim follows.

## Real UI demonstration

The installed `.fba` supplied the executable, loader, libraries, Mesa driver
aliases, X11 compose data, `fetch`, certificate roots, `/etc/services`, manifests
and notices; no SDK source directory was mounted into the app.

Mouse activation increased the saved greeting count from 5 to 6. Keyboard Space
increased it to 7; Tab and Space triggered **Check internet**. The window showed
**HTTPS succeeded; certificate verified**, using the bundled FreeBSD client and
CA store. Reopening retained count 7 and sent no automatic request. The UI
reported UID 1001 and `llvmpipe (LLVM 19.1.7, 256 bits)` as the actual renderer.
Closing through **Close app** returned exit 0 and removed jailed resources.

A separate temporary manifest version `0.2.0-offline-test` set network false and
removed the GPU grant. The same button showed **Internet access denied by this
app's permissions**, and graphics status showed **GPU access off**. The count
remained 7. Rollback restored the exact online image without changing user data.
The temporary test authorization policy was removed.

Actual 960×640 native Xvfb/Xephyr captures are saved locally under the ignored
`dist/demo/` directory: `hello-internet-before.png`, `hello-internet-success.png`,
`hello-internet-reopened.png`, and `hello-internet-denied.png`. These are native
window captures, not generated mockups. The matched success/denial captures
both show count 7. See `docs/evidence/internet-demo-results.json` and
`docs/evidence/access-validation.json` for the machine-readable results and hashes.

## Scope and cleanup

The VM originally had no loaded PF module and forwarding was off. Only that
confirmed-empty disposable VM received the temporary test fixture: a canary host
rule/table plus the required FBA hooks. Tests checked its preservation during app
runs. The fixture was removed afterward and forwarding restored to zero; default
unprovisioned-network refusal was separately checked. Existing physical-host
firewall policy was never changed. The test display and private diagnostic trace
were removed, and the VM was shut down after collecting the local artifacts.

Internet permission currently covers IPv4 TCP/UDP and a specific DNS exception;
IPv6 internet, private-LAN grants and simultaneous app networks are not implemented.
An administrator must integrate the hooks and forwarding into the existing host
policy; FBA does not perform that host policy change automatically. See
[NETWORK.md](NETWORK.md) for setup, permission scope and crash recovery.

DRM render-node plumbing and absent-device fallback are implemented. Physical
GPU/driver compatibility, direct EGL/GBM operation and performance are **not
verified**. The current X11 byte proxy cannot pass DRI3 file descriptors, so GPU
permission alone does not establish accelerated rendering of this window.

No complete FreeBSD desktop session, screen reader, accessibility inspector,
Wayland, GhostBSD, NetBSD, OpenBSD or production isolation assessment was run.
Keyboard activation was exercised in this native software X session. Hostile
kernel/driver inputs, resource quotas, abrupt power loss and broad host firewall
policy variants still need independent qualification.
