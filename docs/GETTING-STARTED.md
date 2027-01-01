# Get started with FBA

FBA packages a FreeBSD application and the files it needs into one `.fba` bundle.
You install that bundle, then run the app from your normal account in its own
FreeBSD jail, the operating system's built-in isolation feature. Each app has
its own saved data and declared permissions.

This guide starts with an offline console app. It needs no firewall setup.
FBA is experimental; use a disposable FreeBSD test system and trusted examples.
The demonstrated platform is FreeBSD 15.1-RELEASE on amd64 (64-bit Intel/AMD
computers). Other releases and
architectures need their own builds and tests.

## Install FBA on the test system

Use the source checkout that contains this guide. Open a terminal in the
repository's top-level directory.

Ask an administrator to install the host dependencies:

```sh
pkg install appjail libucl pkgconf fusefs-libs3 doas polkit python3 xephyr socat xauth \
  sway xdg-dbus-proxy py312-pygobject gtk3
```

Build from your normal account:

```sh
make
```

Then have the administrator install the runtime:

```sh
make install
```

The administrator must also allow your account to launch installed apps. They
should merge the account-specific rule from
[doas.conf.sample](../packaging/freebsd/doas.conf.sample) into the existing doas
configuration, replacing `alice` with your account name. Keep the existing rules.
This rule requires native authentication and permits only FBA's launch helper.
It does not give the app root privileges.

Building and staging FBA do not install app bundles, change firewall policy, or
enable network forwarding. See the [installation details](../packaging/freebsd/README.md)
for package creation and staging into another directory.

## Build your first bundle

Already have a native FreeBSD app installed? The
[existing-app guide](../examples/existing-apps/README.md) shows how to bundle its
original executable and includes examples for Mousepad, Galculator and Evince.

The Go example is a small console app. An administrator installs its compiler:

```sh
pkg install go
```

Back in your normal account, from the repository root:

```sh
fba build examples/hello-go/fba.json
fba info examples/hello-go/dist/org.r-freebsd.HelloGo.fba
```

The first command compiles the source and creates the bundle. The second shows
its name, version and requested permissions. This sample requests no internet,
no host filesystem access and no devices.

`fba info` checks the bundle's structure; it does not prove who published it.
Only build source and recipes you trust. For downloaded applications, use the
[publisher verification instructions](BUNDLES.md#publisher-signatures).

## Install and run the sample

Have the administrator install the sample you just built:

```sh
fba install --allow-unsigned examples/hello-go/dist/org.r-freebsd.HelloGo.fba
```

`--allow-unsigned` is for this local development example. For distributed apps,
use a trusted publisher key and a signed bundle.

Return to your normal account before launching:

```sh
fba run org.r-freebsd.HelloGo
```

After native authorization, the output resembles:

```text
language=Go uid=1001 jailed=1 network=none tcp=0 private=denied counter=1
```

Your UID may differ. `jailed=1` means the app is running in its jail.
`network=none` and `tcp=0` show the offline sample did not connect.
Run it again: the counter increases because the app keeps its saved data.
Each user and app gets separate data.

These are console programs; GUI support for those languages remains a separate release gate.

## Choose another language

Every example includes its source, compiler command, bundle recipe, application
license and its own build/install/run instructions.

| Language | Walkthrough | What the example shows |
| --- | --- | --- |
| Zig | [Hello Zig](../examples/hello-zig/README.md) | A native Zig executable calling FreeBSD APIs through C interop |
| Go | [Hello Go](../examples/hello-go/README.md) | A native executable with Go's runtime included |
| Java | [Hello Java](../examples/hello-java/README.md) | A Java class, bundled Java runtime (JVM) and small native launcher |
| Objective-C | [Hello Objective-C](../examples/hello-objective-c/README.md) | Objective-C method calls with the bundled libobjc2 runtime |
| Rust/egui | [Hello World UI](../examples/hello-ui/README.md) | A graphical app with saved state and explicit desktop permissions |

The four console recipes start offline. Their compilers are build tools;
users of a prebuilt FBA do not need those compilers installed. Follow the Java
walkthrough's build command carefully: its JVM library path applies only to the
build process.

## Build an existing app in GitHub Actions

The [GitHub Action guide](GITHUB-ACTION.md) shows how to add an FBA build to your
app's repository and retrieve its bundle from a workflow run. Start with a
recipe for your app, using the language samples as examples. The guide explains
the available inputs and the FreeBSD target. Check the workflow's Actions run
page to see whether its build succeeded.

## Try the graphical example

The [Rust/egui walkthrough](../examples/hello-ui/README.md) builds a real window.
It requires an ordinary-user desktop session and the documented desktop tools.
For an offline demonstration, set `app.permissions.network` to `false` in its
recipe before building it. Software graphics are available when no usable GPU
render device is present.

## Understand permissions and the firewall

A bundle declares what access the app requests. Installing or updating it is the
administrator's approval step. Editing a source recipe does not change an
already installed app.

- **Internet off:** the app has no internet connection, even if the host can
  reach the internet.
- **Internet requested:** the host must already support FBA's documented network
  setup. Its firewall can still block the app. Unsupported setups refuse launch.
- **Devices requested:** only the approved devices already available to your
  account can be exposed. A GPU request does not guarantee acceleration.
- **File opening:** the graphical sample asks you to choose a file in a host
  dialog. It receives only that approved read-only file.

Apps can save files in their private app storage without sharing host files.
With the separate `file-save` permission, [Save As](SAVE-AS.md) lets you choose
a host folder and a new filename for each export. Only the completed file is
saved; the app gains no folder access. Existing files are never replaced, and
this first version accepts files up to 64 MiB. Try **Save greeting as…** in the
Hello World UI. Cancel creates no file.

FBA does not replace host firewall rules, enable PF or turn on forwarding for
you. Do not disable or replace your firewall to make an example run. Ask the
administrator to review [network requirements](NETWORK.md) if you need internet
access; keep the sample offline if those requirements conflict with host policy.
The [language guide](../examples/languages/README.md#demonstrate-an-internet-grant)
shows how an administrator-approved update grants or revokes internet access.

## Change access and understand limits

Open **About** from the launcher, or use `fba about org.r-freebsd.HelloUI`.
Close the app first, change the available switches and authenticate when asked.
The settings apply on the next launch. A switch cannot add a permission the
bundle did not declare. See [desktop permissions](DESKTOP.md#change-an-installed-apps-permissions)
for authentication setup and terminal alternatives.

Administrators can opt in to [resource limits](BACKEND.md#resource-limits) on
hosts with RACCT/RCTL and ZFS. Those limits cover jailed processes and private
app storage. They are not enabled by default and do not limit exported host
files or all desktop-service resource use.

Compatible apps can also use [standard XDG saving and writable documents](DESKTOP.md#standard-savefile-and-writable-documents)
when an administrator enables the FreeBSD document view. You approve each file.
Apps can reopen approved documents on later launches of the same installation.
The separate FBA Save As flow above remains available without that profile.

[PR #14: zero-setup networking](https://github.com/r-FreeBSD/fba-runtime/pull/14)
is under review. Follow the managed PF instructions when using main.

## Everyday commands

List installed apps and launch one from your normal account:

```sh
fba list
fba run org.r-freebsd.HelloGo
```

You can run several apps at once, with one running copy of each. Close an app
before changing its installation. For a new version of your own unsigned development
sample, the administrator can run:

```sh
fba update --allow-unsigned ./new-version.fba
```

Review its permissions first with `fba info`. Signed applications must use the
[signed update command](../README.md#use-update-and-remove-an-application) with their trusted publisher.

To return to the previous installed version, as administrator:

```sh
fba rollback org.r-freebsd.HelloGo
```

Rollback restores the previous app and its permissions. It does not roll back
saved data. To remove the installed app, as administrator:

```sh
fba uninstall org.r-freebsd.HelloGo
```

Update, rollback and uninstall retain your app data. Data deletion is a separate
administrative action after backup.

## If something does not work

| What you see | What to check |
| --- | --- |
| Build refuses root | Return to your ordinary account before `fba build`. |
| Compiler is missing | Install the build dependency named in that language's walkthrough. |
| Launch authorization is denied | Ask the administrator to check the account-specific doas rule. |
| Release or architecture does not match | Use a host with the same architecture and major version, at the bundle's release or later, or rebuild the bundle on your release. |
| An internet-enabled app refuses launch | Keep it offline or have the administrator review the existing policy against NETWORK.md. |
| GPU unavailable or `llvmpipe` | The app is using software graphics; a GPU permission alone does not establish hardware support. |
| An app was interrupted by a crash or power loss | Launch it again; FBA cleans up its own leftovers first. If it reports that administrator recovery is required, stop and ask the administrator to follow the [recovery instructions](../README.md#failure-and-recovery). Do not delete mounted app directories or flush the host firewall. |

See the [security model](SECURITY.md) for remaining limits.
