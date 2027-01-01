# AppJail backend

FBA uses [AppJail](https://github.com/DtxdF/AppJail) for jail creation, startup and
shutdown. FBA retains its `.fba` format, publisher trust, install/update/rollback,
per-user data, native authorization, permission enforcement and desktop brokers.
Existing bundles need no conversion or rebuild. Install the `appjail` package
alongside the updated host runtime. AppJail 5.11.0 on FreeBSD 15.1 amd64 is the
qualified version for this integration; other versions require validation.

## Division of responsibility

| Responsibility | Owner |
| --- | --- |
| Bundle validation/signatures and installed revisions | FBA |
| Empty jail registration, start and stop | AppJail |
| Runtime policy and post-start kernel-policy checks | FBA |
| Ordinary-user execution after jail entry | FBA |
| Device grants, writable app state and desktop mediation | FBA |
| Internet permission, VNET interface configuration and scoped PF rules | FBA |

The privileged helper invokes AppJail with fixed argument arrays and a clean
environment. Apps cannot provide AppJail options, templates, Makejails, init
scripts, host commands or hook locations. FBA supplies a minimal host-owned
template with an independent VNET, persistent jail, restricted jail permissions
and no exec hooks or automatic device mounts. It verifies the resulting kernel
jail path and restrictions before executing app code as the ordinary caller.
It never executes an image-supplied rc script, shell or loader as root.

## Coexistence with host AppJail

FBA uses a private `APPJAIL_PREFIX` under `/usr/local/libexec/fba-appjail`, with
links to the installed AppJail executable/shared code and an FBA-owned config.
It does not read or edit `/usr/local/etc/appjail/appjail.conf`, host AppJail
hooks, jail templates, metadata, networks or services. Caller environment
variables cannot override this prefix or configuration. There is no silent
fallback to another backend if AppJail is missing or setup fails.

Runtime metadata is under `/var/db/fba/appjail`, separate from AppJail's normal
data. Each launch creates a fresh empty AppJail session at
`jails/fba_<app-name>`, then mounts the selected FBA image at its `jail` directory.
Only that run's device and state mounts are attached. Existing session metadata
or a conflicting live jail causes refusal, not takeover. A lock for
each app serializes its lifecycle operations; different apps run independently.

On exit, AppJail stops the jail, FBA removes its scoped network/device/state
resources and image mount, then removes the owned ephemeral metadata. The
command supervisor reaps AppJail's entire owned child process tree before cleanup,
including on cancellation or timeout. After confirming there is no live jail or
child mount, FBA may force-unmount only its owned nullfs image alias if a dying
VNET jail still retains that root through TCP credentials. The source image and
app data are retained. It never force-unmounts user state or a device mount.
If stopping/unmounting fails, resources
remain for administrator recovery; FBA never recursively deletes a live mounted
session. Updates and removal also reject image-source mounts outside the app's
installation directory.

## Resource limits

Administrators can require resource limits for every app launch on a FreeBSD
host with RACCT/RCTL and ZFS. The profile needs no bundle changes. Existing
installations keep their current launch behavior until an administrator enables
it.

| Resource | Limit |
| --- | --- |
| Processes and threads | 64 processes and 256 threads per jail, including descendants |
| Memory | 2 GiB aggregate virtual address space, 1 GiB sampled resident memory threshold, and 1 GiB swap reservation per jail |
| CPU | Jail-wide RCTL target of 50% of one CPU core, based on sampled CPU use |
| Persistent storage | Up to 1 GiB per installed app and user, including cache and temporary files in app state |

1. Enable `kern.racct.enable="1"` in `/boot/loader.conf`, reboot, and check
   `sysctl -n kern.racct.enable` returns `1`.
2. Mount an administrator-owned ZFS filesystem at `/var/db/fba/data`. On a
   fresh host with an existing pool named `tank`, an example is
   `zfs create -o mountpoint=/var/db/fba/data tank/fba-data`. Budget capacity
   for the number of apps and users, and keep headroom in the backing pool.
3. Once storage is ready, create the root-owned policy marker with
   `install -o root -g wheel -m 0644 /dev/null /usr/local/etc/fba/require-resource-limits`.

For an existing installation, stop all FBA apps and back up
`/var/db/fba/data` before mounting the new filesystem. Move the old directory
aside so the mount cannot hide your only copy. For each user and app with data
to preserve, create a child dataset named `<parent-dataset>/<uid>-<app-id>`
with a `quota` of at most `1G`, mounted at
`/var/db/fba/data/<uid>/<app-id>`. Keep the UID parent directory root-owned
and the app directory owned by that user with mode `0700`. Copy the data
preserving ownership and permissions, then verify it before removing the backup.
For fresh app data, FBA automatically creates this child dataset. For a smaller
budget, an administrator can create the dataset with a lower quota before
launch. Removing the policy marker returns launch to the previous behavior
without removing any datasets.

FreeBSD terminates the jailed process whose sampled resident usage puts the
jail over its threshold. Memory can exceed that threshold between samples.

With the marker present, FBA refuses launch if it cannot verify the app's
storage quota or install its jail rules. FBA installs those rules before app
code runs and removes them on exit or when recovering an owned session.
Reserve the `fba_*` jail namespace for FBA so administrator rules for other
jails stay independent. The policy covers jailed processes and their writable
app filesystem. Host desktop brokers, device memory, Save As destinations,
and total pool capacity have their own resource usage.

## Firewall preservation

FBA does not use AppJail NAT, port exposure, virtual networks, bridge creation,
OCI or firewall provisioning in this backend. Its private configuration disables
AppJail firewall selection, and its jail template contains no network hooks.
Offline apps keep an empty VNET. [Internet-enabled apps](NETWORK.md) use a
private TAP on stock FreeBSD or a managed VNET on a qualified PF host.

Launching an app never reloads root PF rules, enables PF/forwarding, edits
`/etc/pf.conf`, or adds host AppJail firewall hooks. Only FBA's owned child anchor
and per-run states are changed. Existing root rules, unrelated anchors, tables,
states and forwarding policy remain intact. The managed path requires an
administrator-provisioned non-quick `fba/*` hook, root default deny, interface-bound
passes and forwarding. Legacy quick hooks/floating states and other unsupported
policies fail closed. FBA adds no pass rules, so the host alone authorizes traffic.
It never silently migrates an existing policy; see [NETWORK.md](NETWORK.md).

## Recovery and qualification

Before creating anything, FBA writes a record for the launch to
`/var/db/fba/sessions/fba_<app-name>`, and removes it after a clean exit. When the
next launch, update, rollback, uninstall or permission change finds a record and
the jail has no processes, it stops the empty jail and removes the recorded
TAP or epair and PF child anchor, the session's own device and state mounts, its image
mount and its metadata. Each item must match what that launch would have created;
anything unexpected is left in place and the operation is refused. FBA keeps the
record and address reserved if the run was interrupted during interface creation
or the firewall cannot confirm cleanup. A session
without a record, or an app still running without its launcher, is never removed
automatically. A crash can also leave an unused private devfs ruleset, which is
inert and disappears at reboot.

For the remaining cases, recover by hand. A `.` in the app name becomes `_` in
the jail name.
Inspect the exact jail, `/var/db/fba/appjail/jails/fba_<app-name>`, mount table,
private devfs rules and `fba/<jail-name>` PF anchor. Stop only the identified jail
using FBA's private AppJail instance:

```sh
# Administrator recovery only; substitute the observed FBA jail name.
env APPJAIL_PREFIX=/usr/local/libexec/fba-appjail \
  /usr/local/bin/appjail stop -I -- fba_Example
```

After confirming the jail is gone, unmount its observed child device/state
mounts and image mount before removing its session metadata. Preserve the
installed image, publisher keys and `/var/db/fba/data` app data. Never use a
global AppJail cleanup, recursive deletion of mounted trees, or global PF flush
to recover an FBA app.

See [SECURITY.md](SECURITY.md) for the remaining security gates. AppJail is a trusted
root dependency; this integration does not establish production sandbox security.
