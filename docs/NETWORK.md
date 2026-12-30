# Per-app internet and GPU permissions

An administrator approves the permissions in an installed app's manifest.
Review `fba info app.fba` before installing or updating it: updates can request
additional permissions. There are no command-line or environment overrides
that grant an app more access. Authentication authorizes launching that installed
app as the caller; it does not authorize arbitrary commands or a root GUI.

## Internet access

`permissions.network: false` keeps an empty VNET, with no host or internet
interface. `true` requests outbound **IPv4 TCP/UDP internet access**, plus TCP/UDP
port 53 to the first usable non-loopback IPv4 resolver in the host's
`/etc/resolv.conf`. Resolver search domains and host files are not copied.
The app's DNS queries leave through that resolver. Private, loopback, link-local,
multicast, reserved and host destination addresses are denied, apart from the
explicit DNS exception. Incoming connections, raw IP sockets and IPv6 internet
access are not granted. Internet access can transmit app data; grant it only to
apps you trust. This is a network permission, not a domain allowlist.

The initial backend reserves **10.253.0.0/30**, uses an ephemeral epair, and
serializes app launches. It refuses overlapping host addresses or a more-specific
route to the app address. A host using that range needs a different supported
configuration before enabling this backend; changing it is not exposed as an
unvalidated app option. A host using only a loopback DNS stub needs an
administrator-configured non-loopback resolver. Do not substitute an external
resolver without considering the host's privacy policy.

### Administrator provisioning

FBA never enables PF, loads a host ruleset, changes `/etc/pf.conf`, enables IP
forwarding, changes existing host interfaces, or rewrites the default route.
The administrator must already have enabled PF and IPv4 forwarding and integrated
these hooks into the existing policy:

```pf
# In the translation section, before any broader NAT rule that would match FBA:
nat-anchor "fba/*"
# In the filter section, before broad pass rules that could bypass FBA restrictions:
anchor "fba/*" quick
```

Merge these lines into your policy; **do not replace existing rules with this
snippet**. The `fba/*` namespace must be reserved exclusively for FBA. Do not skip
PF filtering on epair interfaces. Review hook placement, routing, outgoing host
policy and forwarding with the host administrator; retain the host's existing
rules and reload them using that host's normal procedure. Host outbound rules
can still deny app traffic. Enabling forwarding is a deliberate host networking
policy change, performed separately from FBA launch, with its own review.

Launch checks the active PF hooks and forwarding. Missing prerequisites fail
closed. It loads only `fba/<jail-name>`, labels app-created states with a fresh per-run identifier, and installs
NAT and deny/pass rules for that run's epair. Root configures the new VNET with
native kernel APIs; it never runs an app-image executable with root credentials.
The app starts only after network configuration, as the invoking ordinary user.

Normal exit and SIGINT/SIGTERM/SIGHUP remove the jail, epair, app-labeled states,
and only that child anchor's filter/NAT rules. Existing host rules, tables,
states, configuration files and forwarding settings are left in place.
SIGKILL or a host crash can leave resources; inspect `jls -n`, `mount -p`, `devfs rule showsets`, `ifconfig -l`,
`pfctl -a 'fba/*' -sr`, `pfctl -a 'fba/*' -sn`, and the app's state mount before
recovery. Remove only the identified app's jail, epair, labeled states and child
anchor rules. Never flush the global firewall or disable PF to recover an app.
Retain a private devfs ruleset until its mount is gone; remove only the identified
FBA ruleset after unmounting. An occupied child anchor prevents a new launch until an administrator resolves it.

## GPU render devices

Add `"gpu"` to `permissions.devices` to request optional DRM render-node access.
Without it the app receives no render nodes and the graphical launcher forces
software rendering. With it FBA checks which `/dev/dri/renderD<number>` character
devices the invoking account can actually open, then exposes only those devices
through a private devfs mount, with render nodes restricted to mode 0600 for
that caller inside this mount. Host device ownership, modes and rulesets are unchanged.
FBA creates an unused private ruleset in 60000–61023, hides all devices, and adds
only the exact permitted paths before mounting it. Those rules also hide newly
attached devices. Exit unmounts the private devfs and removes only its owned
ruleset; other mounts and rulesets are untouched. Host permissions, group memberships,
drivers, display ownership and firewall rules are unchanged. No `card*`, control
nodes, host `/dev` bind mount, GPU passthrough or elevated GPU privilege is granted.
No accessible render node means a visible software fallback, not a launch error.
`dev/dri` is reserved and cannot be supplied by a bundle.

An app must bundle appropriate userspace drivers and use a render-node-capable
API such as EGL/GBM. The Hello World recipe includes Mesa EGL/GBM and Intel/AMD/
virtio driver names in addition to software rendering. The SDK retains safe
relative library aliases instead of copying the same driver object repeatedly.
Vendor-specific GPU stacks are not qualified.

The current authenticated nested X11 byte proxy cannot carry DRI3 file
descriptors. **A GPU permission does not establish accelerated rendering of that
window.** Hello World reports `GL_RENDERER` separately from device availability;
`llvmpipe` is software. Render nodes enable apps designed to use them directly,
but physical GPU operation, driver/jail compatibility, performance and a desktop
transport with hardware acceleration still require hardware acceptance tests.
Render-node access shares a kernel driver and expands the sandbox's attack surface.

## Hello World demonstration

The supplied recipe requests internet and optional GPU access. After host
provisioning, build/install it normally and click **Check internet**. Only this
explicit click sends a request, to `https://example.com/`; the GUI remains
responsive. The bundled FreeBSD `fetch` client verifies TLS using the certificate
bundle and public service-name database copied from the build environment; rebuild to update that trust store.
There is no telemetry or automatic startup request. HTTPS failure is shown in
the UI, including certificate or network errors. The window also shows the actual
UID, GPU availability, graphics renderer, and persistent greeting counter.

For an offline variant, set `app.permissions.network` to `false`, change the
version and rebuild/update. The UI reports the denial when clicked, and the
kernel network remains disconnected. Remove `"gpu"` to deny render-node access.
