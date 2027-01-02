# Desktop permissions

FBA runs the GUI and desktop brokers as the invoking ordinary user. Desktop
launchers use polkit to authorize the root jail helper. Terminal launch uses
doas. Each helper can launch only an installed app ID.
App permissions come from that installed, locked manifest. The AppJail
[backend](BACKEND.md) changes jail lifecycle only; these desktop permissions and
ordinary-user brokers retain the same contract. Installing or updating
an app is the administrator's permission approval step; review `fba info` first.
There is no runtime override that grants additional permissions.

For a Wayland application:

```json
"permissions": {
  "network": false,
  "filesystem": [],
  "devices": ["wayland"],
  "desktop": {
    "file-open": true,
    "file-save": true,
    "notifications": true,
    "accessibility": true
  }
}
```

Omitted desktop permissions default to false. Unknown keys, non-booleans,
desktop permissions without a GUI transport, and simultaneous `wayland` and
`nested-x11` are rejected. GPU/audio/camera are separate device permissions;
see [NETWORK.md](NETWORK.md). App dependencies are bundled userspace libraries,
not host capability grants.

## Change an installed app's permissions

Choose **About** from the Hello World launcher's menu to see current
permissions. Close the app first, then use its switches and authenticate
in your desktop prompt. Your settings apply on the next launch. The
available switches are limited to the permissions declared in the bundle.

Use a desktop with launcher actions and an active local session recognized
by polkit. Start system D-Bus and use the authentication agent provided by
your desktop. If the agent is missing, graphical actions fail without applying
changes. Opening a GUI app or uninstalling from the launcher requires
administrator authentication. Editing your own permissions uses your account.
You can also open About from a terminal with `fba about org.r-freebsd.HelloUI`
and the optional doas rules.

FreeBSD process-visibility restrictions can prevent polkit from identifying
the requesting account. In that configuration, About can display permissions
and the authorized terminal commands provide access to changes.

![Example About window with internet access off and graphics acceleration on](screenshots/hello-world-about.png)

The **Uninstall** button asks for confirmation and separate administrator
authorization. Removing the installation keeps each user's saved app data.

![Uninstall confirmation offers Cancel and Uninstall](screenshots/hello-world-uninstall.png)

## Isolated Wayland

The frontend starts Sway with a private configuration, no Xwayland, no shell
bindings, no startup commands and no included host configuration. It can nest
under an existing X11 or Wayland session. Without the GPU grant or an accessible
render node it uses Pixman; the sample's EGL renderer falls back to Mesa software.
The app receives one private `WAYLAND_DISPLAY=wayland-1` socket in
`/.fba-session`, without `DISPLAY`, host X authority, host Wayland socket or
compositor IPC. Sway's control socket and configuration stay in a separate host
0700 directory. The app may interact with its own compositor/display only.
Unix descriptor passing is preserved, unlike the legacy X11 byte proxy.

The compositor and brokers are part of the trusted desktop boundary. The frontend
monitors them; failure closes the app. Native parent-death supervision terminates
the privileged helper and ordinary desktop children if the frontend dies. A
private lifetime pipe also cancels the helper during failed setup. Graceful
cleanup removes the jail, mounts, owned epair/PF child rules and private devfs
rules. On cancellation the app gets SIGTERM and 5 seconds to finish while its display
and file dialogs stay available. After a killed helper or host crash, the next
launch cleans up the recorded session; see [BACKEND.md](BACKEND.md).

`nested-x11` remains available for existing bundles through a dedicated Xephyr
server and private cookie/proxy. It retains X11's broader protocol attack surface;
prefer `wayland` for new applications. Neither path exposes the host X cookie.

## Standard XDG FileChooser

FBA enables portal routing for GTK 3 permissioned apps that use a standard
file chooser. An app can register its own name on the private session bus.
Custom file choosers continue to see the filesystem inside the jail.

Apps with `file-open` can call `org.freedesktop.portal.FileChooser.OpenFile` at
`/org/freedesktop/portal/desktop` on their FBA session bus. For GTK apps that
use a native file chooser, set `GTK_USE_PORTAL=1` in the app's launcher when
it should use this interface. Direct GIO and portal clients can subscribe to
the standard `Request.Response` signal and cancel with `Request.Close`.

The desktop user chooses which local files to share. The app receives URIs
inside `/.fba-session/documents`, backed by copies of the approved regular
files. Edits to a copy stay in the app. Each launch can import up to 16 files
and 64 MiB total, and the session copies are removed with the app's session.
The interface supports ordinary single and multiple selections and file
filters. Directory requests are refused.

FBA uses a separate session bus for each app with `file-open`. When the
same app has notification or accessibility permission, FBA relays only the
corresponding filtered calls and signals. The standard read-only Settings
interface exposes the host toolkit's color-scheme and reduced-motion preferences.
Existing applications can use the FBA file-descriptor protocol below.

### Standard SaveFile and writable documents

![Standard XDG SaveFile chooser demonstrated on FreeBSD](screenshots/xdg-save-file.png)

Standard SaveFile on FreeBSD with administrator-enabled document access.


On FreeBSD hosts that opt in, apps with `file-save` can call the standard
`FileChooser.SaveFile` method. A user can approve a new filename or confirm
replacement of an existing file. Apps with both `file-open` and `file-save`
can also request a writable single-file grant through `OpenFile` with the
`writable` option. The chooser labels the request as an edit. The returned
`file://` URI points to `/.fba-documents` inside the jail. Programs can store
the URI and reopen it on later launches of the same installation.

The host broker grants one regular file at a time in a user-owned directory
with ordinary permissions. Its FUSE view exposes that file and private
temporary files needed for atomic replacement. Host siblings and directories
remain outside the grant. Files created or written through the view are
limited to 64 MiB. Up to 128 grants can be stored for an installation. An
interrupted process can leave a hidden `.fba-write-*` temporary file next
to an approved destination. The host user can remove it after the app stops.

Turn off **File Save** in About to hide the writable view on the next
launch. Re-enabling the permission restores that installation's approved
files. A fresh installation gets a new grant identity, even if it uses the same
app ID. Existing app data and approved host files are retained across uninstall.

The administrator must load `fusefs`, provision ordinary-user FUSE mounts,
and create `/usr/local/etc/fba/writable-documents` as a root-owned regular file
with mode `0644`. FreeBSD's `vfs.usermount=1` option enables eligible
ordinary-user mounts systemwide. Use it only where the administrator approves
that policy. FBA launch does not adjust it. With the writable document profile
disabled, applications can use the separate FBA Save As protocol below.

## Read-only file consent

With `file-open`, the app receives `FBA_PORTAL_SOCKET=/.fba-session/portal`.
It connects to that Unix stream and sends exactly `OPEN\n`. The ordinary-user
broker verifies the peer UID with FreeBSD `getpeereid`, then displays a native
GTK file chooser titled **Share a file with <app ID>**. The app cannot supply a
host filename, dialog title, executable or action. The user selects one regular
local file and explicitly chooses **Share read-only**, or cancels.

The reply is `OK\n` plus one read-only descriptor via `SCM_RIGHTS`, `CANCEL\n`
without a descriptor, or `ERROR\n` without a descriptor. Clients must handle
partial stream reads, reject extra/truncated descriptor messages, set close-on-exec,
and verify the descriptor is a read-only regular file. The sample implements this
in `src/portal.rs`. It previews at most 4 KiB. No host path or directory is passed.
The broker walks directory descriptors without following untrusted symlinks,
checks the selected inode before/after opening, rejects special files, limits
request size and cancels an unanswered chooser after five minutes. Root-owned
non-writable directory aliases such as FreeBSD `/home` are supported.

A file descriptor grants continuing read access to that file until the app closes
it or exits; it is not a snapshot or a revocable permission. Apps with internet
access can transmit selected data. This initial FBA-specific capability broker
provides open/read and a separate save transaction. URI opening, print, clipboard,
screenshot, screencast and full XDG portal integration remain separate work.

Do not forward `org.freedesktop.portal.Desktop` directly to the host: upstream
portals need an FBA app identity and permission backend, or can mistake the proxy
for an unrestricted host application. The current filtered bus does not expose it.

## Save As consent

With the separate `file-save` permission, the ordinary-user broker opens a host
Save As dialog for each request. It creates a new file in the user-selected
location after receiving a complete, explicitly committed upload. The app
receives no folder, path or writable host-file descriptor. Existing entries are
never overwritten. The initial limits are 64 MiB and five minutes per upload.
Cancellation and disconnection before commit leave the destination untouched.
See [Save As](SAVE-AS.md) for user steps, the language-independent stream
protocol, failure recovery and native tests. Opening files does not authorize
saving; saving does not authorize opening files.

## Filtered D-Bus and accessibility

Without a grant, session/system and AT-SPI addresses point to nonexistent sockets.
No host system bus is forwarded. Granted session access uses `xdg-dbus-proxy
--filter`, permitting only the notification interface's four methods and its
action/closed signals. Unrelated services and arbitrary name ownership are denied.
Notifications are app-controlled content and should be treated as such.

Accessibility additionally exposes read-only `org.a11y.Bus` settings and a
separate filtered AT-SPI bus. Only registry registration/unregistration, registered
event discovery and corresponding listener signals are callable. Peer discovery
is permitted for screen readers to query the app's exported accessibility tree;
the app cannot walk the host accessibility tree or change screen-reader settings.
This is a deliberate trust channel to host assistive technology. Do not broaden
it to unrestricted AT-SPI calls or `--talk=*` to resolve toolkit issues.

The sample enables AccessKit, supplies named controls and a named window, announces
status with polite live regions, supports keyboard focus/activation and 100–200%
scaling with scrolling. Broader toolkit and assistive-technology support remains a release gate.
