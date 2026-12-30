# FreeBSD host installation

The host runtime depends on `textproc/libucl` and `sysutils/appjail`. OpenSSL's `libcrypto` and
`libjail` are available in FreeBSD base. `libarchive` may resolve to base or
ports; `pkg create` records the selected provider. Ordinary-user authorization
uses `security/doas` and an administrator-reviewed rule. The SDK and graphical
frontend use `lang/python3`; nested graphical launch also requires Xephyr, socat,
and xauth. Wayland launch uses Sway; desktop mediation uses xdg-dbus-proxy,
py312-pygobject and GTK3. Compilers are build-host tools; they are not required inside an app
bundle or to launch a prebuilt FBA.

```sh
make
make install DESTDIR=/tmp/fba-stage PREFIX=/usr/local
```

Staging installs `/usr/local/bin/fba` and `/usr/local/libexec/fba-run-helper`
and the ordinary-user `libexec/fba-session-child` supervisor with mode 0555 and no setuid bits, the read-only `libexec/fba-build.py` and
`libexec/fba-gui.py` and `libexec/fba-portal.py` tools, plus documentation, the MIT license, and an
authorization example and the complete Hello World UI source/recipe/notices
under `share/examples/fba-runtime/hello-ui`. Build outputs and Cargo target
directories are excluded. Install
into root-controlled directories. The qualified prefix and localbase are
`/usr/local`; custom runtime tool locations remain unverified.

`doas.conf.sample` is documentation, not an automatically installed or enabled
policy. An administrator merges the account-specific rule into the existing
configuration. It requires authentication and permits only launch of an
installed app as that authenticated account. Do not add `keepenv`, `nopass`, a
shell command, a user override, or unrestricted administrative FBA access to
make desktop launch convenient.

No trust keys, app images, user data, firewall rules, services or authorization
policy are installed by `make install`. Preserve those independently when
upgrading or removing the host executable. Use `make package` with libucl, doas, python3, xephyr, socat, xauth, sway, xdg-dbus-proxy, py312-pygobject and gtk3
installed to create an experimental
native package in `dist/`. The package records the installed dependency
versions and explicit root/wheel file ownership, and can be built as an ordinary
user. Creation, install/use/delete were checked in a disposable FreeBSD VM; a
Ports submission, host-package upgrade matrix, policy preservation checks, and
signed release delivery remain gates.

The package installs an isolated AppJail prefix/config/template under
`libexec/fba-appjail`; it does not replace host AppJail configuration. See
[backend ownership and recovery](../../docs/BACKEND.md). AppJail owns its own
license/notices through its native dependency package. FBA does not vendor its
implementation.
