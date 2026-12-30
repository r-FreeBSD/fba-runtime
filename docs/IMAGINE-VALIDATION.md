# Native Imagine FBA image-export qualification

Checked on **FreeBSD 15.1-RELEASE amd64**, UFS, FBA runtime **0.4.4** and native
Rust **1.98.1**, in the dedicated test VM. The real Imagine desktop application
was compiled, packaged and launched as ordinary UID **1001** in an AppJail-backed
kernel jail. Its gallery and Save As workflow used isolated Wayland and software
graphics, nested on a private Xvfb display.

This qualification covers an **offline gallery and PNG export**. It does not
establish AI generation, ComfyUI, CLIP/caption workers, host Oqelith access,
physical GPU operation or complete screen-reader speech. The recipe grants no
network, host folders, GPU, audio, microphone or camera access. It grants
`file-save` and filtered accessibility access through the existing desktop stack.

## Source and bundle

Imagine base: `e2201f9cefac5e14292c1b85ad34a5ac2d82f653`.
The isolated integration branch is `work/freebsd-fba-export`; its exact commit,
critical source hashes, dependency revisions and bundle hash are recorded in
[evidence/imagine-validation.json](evidence/imagine-validation.json).
Existing uncommitted Imagine changes were left untouched. The reproducible
[source patch and recipe](../examples/imagine/README.md) are included in this repo.

The integration adds the ordinary-user Save As client, a gallery export action,
and a confirmation/error status beside the button with a polite live region.
It enables Wayland/AccessKit and corrects the style dependency package alias to
`eridu-style`, retaining the existing `tavru_style` imports and visual design.
It preserves PNG bytes rather than re-encoding a downscaled preview.

The SDK built the FBA as an ordinary account, validated its image and dependencies,
and included native/Rust/font/local-client license material. Registry archives
that omit workspace license texts have supplemental notices/declarations with
recorded provenance. Some egui crate VCS URLs were unavailable: their declared
Apache-2.0 option is supplied with its standard text and the published Cargo
license/author declarations. No missing-notice check was disabled.
The local development artifact is **unsigned**, app ID `org.r-freebsd.Imagine`,
version `0.1.0-fba1`. It was installed with explicit `--allow-unsigned` for testing.
No models or inference services are included.

## Observed checks

- **35 native Rust tests passed**, including the Save As client's consent,
  cancellation, malformed-response and acknowledgement tests. One existing live
  Oqelith smoke test was ignored because the required service was absent.
- **Two native Python fixture/verifier tests passed.** They check the original
  PNG's CRC/decompression, new-gallery refusal, exact export bytes and mode/owner.
  FreeBSD's separate `py312-sqlite3` package was installed as a test prerequisite.
- The actual GUI displayed the original **640 × 400**, **106884-byte** calibration
  PNG in a fresh private gallery. It is a synthetic test pattern, not an AI output.
- Keyboard Space opened the named host Save As chooser; Escape cancelled it.
  Cancellation created no file. An existing filename was refused and its original
  contents were retained.
- A new filename produced the exact original PNG bytes, owned by UID 1001 with
  mode **0600**, and the app displayed its completed-save confirmation beside the
  button. No upload temporary files remained.
- A permission-revoking FBA update disabled the real Save button and removed the
  save socket. Rollback restored the enabled button and private socket. The
  private gallery survived update/rollback.
- Kernel `jls`/`ps` attested the jailed app's ordinary UID; the recorded successful
  save ran in jail ID 5. The private file chooser ran outside that jail as the
  same ordinary desktop user.

The PNG SHA-256 is
`f65cac93497535fed9a6659a7c48007d8933f21efac29a76eb56e1c63b771e8f`.
[Native unit output](evidence/imagine-native-final-tests.log),
[fixture tests](evidence/imagine-native-fixture-tests.log),
[FBA build output](evidence/imagine-native-fba-final-build.log) and the
[structured record](evidence/imagine-validation.json) separate these claims.

## Screenshots and preservation

The [example walkthrough](../examples/imagine/README.md), root README and Imagine's
patched README show actual rendered captures. [Screenshot provenance](images/README.md)
records hashes and target details. No generated UI mockups or personal images
were used. A named/accessibly exposed Save button and keyboard actions were
checked; AT-SPI cache-signature warnings were observed, so screen-reader speech
is not certified by these tests.

The recorded pre/post baseline matches: disk PF configuration, PF-unloaded
state, forwarding off, AppJail host configuration/shared files, unrelated
mounts/jails/interfaces and the existing HelloUI data/counter of 11. No physical
host firewall configuration was modified. Because the app was offline, no PF
fixture or active-policy reload was needed or performed.

The temporary helper-specific noninteractive test authorization was removed;
shipped setup instructions retain native authentication. The test app and
synthetic private state were removed, while review artifacts were retained.
The dedicated VM was shut down and its original definition and management
networking restored; final restoration facts are in the structured record.

The portal still creates **new files only** and refuses nontrivial ACLs or
filesystems lacking hard links. Imagine's managed-image reader currently caps
PNG input at 16 MiB; the portal cap is 64 MiB. This work does not establish a
production sandbox, signed release, complete desktop portals or other BSD targets.
