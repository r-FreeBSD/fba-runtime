# Save a file outside an FBA

An FBA can save into a location you choose on the host. The app asks to save;
a host file dialog names the requesting app; you choose the folder and a **new
filename**, then press **Save new file**. Cancel creates no file. The app never
receives your folder or its path, and cannot browse other files there.

This first version accepts files up to **64 MiB** and creates new files only.
Choose a folder you own which other users cannot write, such as your Pictures
folder. Folders or inherited file permissions with nontrivial extended ACLs are
refused without changing their ACLs. If the name already exists, choose another
name and try again. Existing
files, symlinks, and directories are never replaced. Network filesystems without
hard-link support refuse the save safely. Private app storage remains available
without this permission.

## Try the Hello World sample

Build and install runtime **0.4.4** using the [getting started guide](GETTING-STARTED.md).
Then build the updated [Rust Hello World UI](../examples/hello-ui/README.md).
Its source and recipe are included in the repository and native runtime package.

```sh
# Ordinary build account, in the repository root:
fba build examples/hello-ui/fba.json
# Administrator, for this unsigned local development sample:
fba install --allow-unsigned examples/hello-ui/dist/org.r-freebsd.HelloUI.fba
# Use fba update --allow-unsigned instead if this development app is installed.
# Ordinary desktop account:
fba run org.r-freebsd.HelloUI
```

The recipe also demonstrates internet and device permissions. If your host is
not provisioned for internet-enabled FBAs, set `app.permissions.network` to
`false` before building. Save As works offline and needs no firewall changes.

In the app, press **Save greeting as…**. Choose a new filename such as
`fba-greeting.txt` in the host dialog. The app reports success only after the
broker confirms the completed save. Open that file on the host: it contains a
greeting and the sample's saved greeting count. Try Cancel and an existing
filename too; neither should change your files. The button, dialog and status
are named text controls; use Tab and Space to activate the button.

Applications can use the same portal to export encoded images or other file formats.

## Add saving to an application

Declare the permission in the app recipe, independently of opening files:

```json
"permissions": {
  "network": false,
  "filesystem": [],
  "devices": ["wayland"],
  "desktop": {"file-save": true}
}
```

Build a new bundle and have the administrator review and install/update it.
An omitted or false permission leaves the save socket absent. The app still
needs your approval in the host chooser on **every save**. No remembered folder
grant or runtime permission override is added.

The language-independent interface is an AF_UNIX stream at
`FBA_SAVE_PORTAL_SOCKET`, present only with the installed permission. Connect
once for each save; never send a host path or a caller-controlled dialog title.

1. Send `SAVE\n`. Wait for `READY\n`, `CANCEL\n` or `ERROR\n`.
2. After `READY\n`, send the byte count as canonical decimal followed by `\n`,
   then exactly that many bytes (0 through 67108864).
3. Send `COMMIT\n`. Wait for `SAVED\n` before reporting success.

`CANCEL\n` instead of the count or commit aborts the operation. Closing the
connection before commit also aborts it. Unknown/malformed requests fail closed.
Clients must handle partial stream reads/writes. There are **no descriptors or
host paths in Save As replies**. The Rust client is
[`examples/hello-ui/src/portal.rs`](../examples/hello-ui/src/portal.rs):

```rust
match portal::save_file(encoded_image.as_slice())? {
    Some(()) => { /* Confirmed saved. */ }
    None => { /* User cancelled; nothing was created. */ }
}
```

The host dialog expires after five minutes. After approval, a separate
five-minute total deadline covers upload and commit. There is one request at a
time per app save broker. Encode the content before requesting a save. If the
connection fails after commit, completion may be unknown: ask the user to check
the chosen location before retrying. Never automatically replace or delete it.

## How files are protected

The broker runs as the ordinary desktop user and verifies the connecting UID
with FreeBSD `getpeereid`. Native
[`acl_is_trivial_np`](https://man.freebsd.org/cgi/man.cgi?query=acl_is_trivial_np&sektion=3&manpath=FreeBSD+15.1-RELEASE)
checks refuse extended ACLs on the directory and temporary file, so mode bits cannot hide extra access. Installed permissions determine separate open/save
sockets. Sending `SAVE` to the read-only socket is refused before a dialog opens.
Only the host chooser supplies a destination. Parent directories are walked
through descriptors without untrusted symlinks; the approved directory is held
open throughout the transaction. Trusted root-owned aliases such as FreeBSD's
`/home` link are supported.

An upload is written into a randomly named mode-0600 temporary file in that
directory. Length and elapsed time are bounded. The broker flushes the complete
content, then publishes it with an exclusive hard link and flushes the directory.
FreeBSD's [linkat contract](https://man.freebsd.org/cgi/man.cgi?apropos=0&manpath=FreeBSD+15.1-RELEASE+and+Ports.quarterly&query=linkat&sektion=2)
refuses an existing destination atomically, including one created during upload.
The final file is owned by the desktop user with mode 0600. The app has no
descriptor to modify it after saving. No host folder is mounted into the jail.

Ordinary cancellation, timeout, malformed data and I/O failure remove temporary
files. A broker SIGKILL or host crash can leave a hidden `.fba-save-*` file in the
chosen directory; inspect and remove it after ensuring no save is active. A
directory-flush or acknowledgement failure after publication can leave a
complete file with an unconfirmed outcome. Overwrites, files larger than 64 MiB,
folder grants remain outside this FBA-specific export implementation. The
standard document flow below has its own permissions and limits. Administrator-enabled [app storage quotas](BACKEND.md#resource-limits) cover
private app state. Files exported to the host are outside that quota.

## Native checks

Run the broker transaction suite as an ordinary account on FreeBSD:

```sh
python3 tests/test_portal.py
python3 tests/test_save_portal.py
cargo test --locked --manifest-path examples/hello-ui/Cargo.toml
```

The tests cover exact bytes/mode, native peer credentials, cancellation,
disconnects, malformed/oversized requests, timeouts, path/link refusal, concurrent
destination creation, held directory identity, I/O failure and temporary-name
collision. They inject synthetic chooser results and do not claim a GUI check.

Inside a disposable FreeBSD VM with the matching runtime installed:

```sh
FBA_TEST_PRIVILEGED=1 FBA_TEST_AUTH_HELPER=1 python3 tests/test_runtime.py
```

The jail test uses an ordinary-user test broker and a static C client inside
the real FBA jail. It checks save permission, revocation on update, restoration
on rollback, hidden host folders, output ownership and resource cleanup. Only
the graphical endpoint is stubbed for this protocol test. No PF fixture or
forwarding changes are required.

## Standard XDG saving and writable documents

Compatible apps can use standard XDG SaveFile and persistent writable document
access when an administrator enables the [FreeBSD document view](DESKTOP.md#standard-savefile-and-writable-documents).
The user approves the file in a host dialog. SaveFile can create a new file or
replace an existing file after confirmation. Approved document URIs can be
reopened on later launches of the same installation.

![Standard XDG SaveFile chooser demonstrated on FreeBSD](screenshots/xdg-save-file.png)

Standard SaveFile on FreeBSD with administrator-enabled document access.
