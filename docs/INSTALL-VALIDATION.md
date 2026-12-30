# Installation and packaging Action qualification — 0.4.3

Target: FreeBSD 15.1-RELEASE amd64, AppJail 5.11.0, native base Clang.
The changes address the two remaining installation findings from the Unix
engineer review. Runtime jail and PF policy code are unchanged.

## Installation fixes

The private AppJail links are replaced without following existing directory
symlinks (`ln -sfn`). A repeat install therefore cannot create a self-link in
AppJail's shared-code directory outside `DESTDIR`.

The generated private configuration is rendered into an owned temporary file.
FreeBSD `install -S` copies it safely and replaces the destination with mode
0444, instead of trying to truncate the existing read-only file. Failed rendering
leaves the previous config in place; temporary files are removed. A directory,
including a symlink to a directory, at the config destination is refused.

`tests/test_install.py` performs actual repeated staging as an ordinary account,
using a simulated real host prefix outside the staging root. It checks all
simulated host files, metadata and link targets before and after each install.
It also tests configuration links to an outside file and directory. Those
focused native tests passed before the full native regression run.

## Reusable Action

The repository-root `action.yml` packages a caller's existing app from its FBA
recipe in a FreeBSD VM and uploads the unsigned result. Input-boundary tests
cover recipe traversal/escaping aliases, unsafe package arguments, library
paths, reserved output paths and local-action staging without recursive copies.
The actual VM build helper is also exercised natively, separately from the
GitHub-hosted wrapper; see the exact results below.

Builds run as an ordinary account with a restricted environment. App permissions
are retained from the recipe. No app is installed or launched by the Action,
and it does not provision PF, forwarding or authorization policy. Compiler
package installation and SDK installation occur only in the disposable build
VM. Use trusted source and GitHub-hosted Ubuntu runners; self-hosted runner
administration and adversarial build isolation are outside this qualification.

The [Action guide](GITHUB-ACTION.md) describes inputs, artifacts and current
limitations. Authored workflow YAML, native helper execution and a successful
hosted workflow are distinct claims. Recorded results must identify which were
observed, rather than treating one as proof of the others.

## Evidence and preservation

Exact native test counts, package/source hashes, ordinary-user staging results,
Action helper results, and restored VM state are recorded in
[evidence/install-validation.json](evidence/install-validation.json). Native
logs accompany that file. Runtime policy source hashes remain those qualified
in [FIREWALL-VALIDATION.md](FIREWALL-VALIDATION.md).

The tests preserve existing host AppJail data/configuration, app images/data,
root firewall policy, unrelated states and tables. Optional firewall tests use
only an explicitly marked disposable VM fixture and restore its initial state.
No physical host firewall configuration is edited. Temporary VM management
changes are restored after testing.

The README screenshots are real captures with their own
[provenance](images/README.md): the existing Rust UI recording and a fresh
0.4.3 console demonstration. Neither substitutes for install regression tests.
Physical GPU/camera/audio, new-language GUI toolkits and production security
certification remain separate qualification work.
