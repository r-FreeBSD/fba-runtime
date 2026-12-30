# Save As qualification — runtime 0.4.4

Target: **FreeBSD 15.1-RELEASE amd64**, UFS, native Clang, Python 3.12,
Rust/egui Hello World 0.4.0, GTK 3, nested Sway/Wayland and software graphics.
Save As has a separate `file-save` permission and ordinary-user consent broker.
The PF/network backend and host firewall policy are unchanged.

## Observed checks

| Check | Result |
| --- | --- |
| Strict native C build as ordinary UID 1001, `-Werror` | Passed |
| Runtime suite | 22 passed; 2 opt-in PF fixture tests skipped |
| Read-only file portal, including native `getpeereid` | 6 passed |
| Save As transaction, permissions, races and recovery | 16 passed |
| SDK/frontend policy boundaries | 15 passed |
| Ordinary-user repeat install/staging | 2 passed |
| Packaging Action input boundaries | 3 passed |
| Native Rust client/state tests | 4 passed |

There are **64 distinct passing Python tests and four passing Rust tests**.
The new jail permission/update/rollback test was also rerun after final ACL
validation was added; that repeated pass is not counted twice. The original
runtime run and the final focused suite are separate logs in
[evidence](evidence/save-validation.json). Two deliberately gated PF fixture
cases were not enabled: this feature requires no networking, and PF remained
unloaded with forwarding off. This is not a new internet/firewall qualification.
The language network matrix and GitHub-hosted Action were not rerun.

The native jail regression uses a static C client launched by the installed
helper as `nobody`, with a test-only ordinary-user broker. It checks a successful
export, revocation after update, restoration after rollback, hidden host folders,
mode/ownership, and unchanged jails, mounts, interfaces, devfs and forwarding.
Its display endpoint and chooser choice are synthetic. No unattended chooser
option or test consent bypass is shipped in the product.

The transaction suite checks binary and empty content, fragmented messages,
separate OPEN/SAVE modes, peer denial, cancellation, disconnects, malformed and
oversized lengths, deadlines, symlink/special-file refusal, directory identity,
concurrent destination creation, temporary-name collision, write/publish failure,
and complete-file recovery after lost acknowledgement or directory-flush failure.
Native UFS mode/ACL checks passed; nontrivial ACL rejection and inherited-file
cleanup also have injected API-boundary tests. Other filesystems, real extended
ACL configurations and network shares are not qualified by this run.

## Actual graphical sample

The updated Hello World UI was built as ordinary UID **1001**, packaged and
installed under the separate test ID `org.r-freebsd.SaveDemo`, with internet,
GPU, audio and camera off. It used the real GTK host chooser and an isolated
Wayland compositor nested on a private Xvfb display. Existing HelloUI was not
updated for the demonstration.

Keyboard Space activated **Save greeting as…** and Escape cancelled the chooser.
Cancel created no file. An existing filename was refused and its contents stayed
unchanged. Choosing a new filename saved exactly:

```text
Hello from an FBA!
Saved greetings: 0
```

The result was owned by UID 1001 with mode **0600**, and no upload temporary
files remained. The app displayed its completed-save confirmation. The named
Save button appeared as an accessible button in AT-SPI. Screen-reader speech
for this new workflow, complete desktop/theme/scale coverage, physical graphics
hardware and Imagine itself were not checked.

The [actual chooser screenshot](images/save-as-dialog.png) is embedded in the
README and [Save As guide](SAVE-AS.md). Its [provenance](images/README.md) records
the target and test identity. It is not a generated UI mockup. The isolated test
used a temporary, helper-specific noninteractive doas rule, removed afterwards;
the shipped authorization instructions continue to require native authentication.

## Installation and preservation

The 0.4.4 native package includes the Save As guides, screenshot and updated sample
source. Build, install, integrity and final cleanup results are recorded in
[evidence/save-validation.json](evidence/save-validation.json).
Existing host AppJail configuration/shared files, disk PF configuration,
forwarding, authorization policy and the existing HelloUI greeting data are
compared with their pre-test baseline. The test app/data, jails, mounts and
private displays are removed; the dedicated VM's temporary loopback management
connection is removed and its original definition restored after qualification.

The first implementation creates new files only, accepts at most 64 MiB per
save, and refuses nontrivial extended ACLs without changing them. Filesystems
must support hard links. Abrupt broker/host death can leave a hidden temporary
file, and a failure after publication can leave a complete file with an
unconfirmed result. See [the precise recovery contract](SAVE-AS.md).
This does not establish production sandbox security or full XDG portal support.
