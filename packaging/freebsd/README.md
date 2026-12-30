# FreeBSD host installation

The host runtime depends on `textproc/libucl`. `libarchive`, OpenSSL's
`libcrypto`, and `libjail` come from FreeBSD base. Ordinary-user authorization
uses the optional `security/doas` package and an administrator-reviewed rule.
Python is a test dependency, not a runtime dependency.

```sh
make
make install DESTDIR=/tmp/fba-stage PREFIX=/usr/local
```

Staging installs `/usr/local/bin/fba` and `/usr/local/libexec/fba-run-helper`
with mode 0555 and no setuid bits, plus documentation, the MIT license, and an
authorization example under `share/`. Install
into root-controlled directories. Build with the final `PREFIX` so the frontend
finds the corresponding native authorization helper.

`doas.conf.sample` is documentation, not an automatically installed or enabled
policy. An administrator merges the account-specific rule into the existing
configuration. It requires authentication and permits only launch of an
installed app as that authenticated account. Do not add `keepenv`, `nopass`, a
shell command, a user override, or unrestricted administrative FBA access to
make desktop launch convenient.

No trust keys, app images, user data, firewall rules, services or authorization
policy are installed by `make install`. Preserve those independently when
upgrading or removing the host executable. Use `make package` with libucl and doas installed to create an experimental
native package in `dist/`. The package records the installed dependency
versions and explicit root/wheel file ownership, and can be built as an ordinary
user. Creation, install/use/delete were checked in a disposable FreeBSD VM; a
Ports submission, host-package upgrade matrix, policy preservation checks, and
signed release delivery remain gates.
