# Documentation screenshot sources

These images are captures of the project's native FreeBSD demonstrations.
No generated UI mockups are used.

## hello-world.png

Copied byte-for-byte from `dist/demo/hello-firewall-https.png`.
SHA-256: `6ab6a2453476114665e10816ce330ec46835b8b29f5dd3ba29d3fd60f34938b8`.

Recorded on 2026-12-30 using FreeBSD 15.1 amd64 and FBA runtime 0.4.1.
The unchanged Hello World UI bundle runs as UID 1001 with isolated Wayland,
software rendering (`llvmpipe`) and a separately provisioned internet grant.
The screenshot records a successful certificate-verified HTTPS check.
It does not establish current-package installation, physical GPU operation or
new GUI language support. See [FIREWALL-VALIDATION.md](../FIREWALL-VALIDATION.md)
for that recorded qualification.

## native-language-demo.png

SHA-256: `930c46aa643afe773dd3a7669afb96e376d6c5d6dcd0171b8ef5aa54202e5632`.

Fresh capture on 2026-12-30 using FreeBSD 15.1 amd64 and the installed,
integrity-checked FBA runtime package 0.4.3. An ordinary `fbatest` terminal
(UID 1001) runs each of the four actual offline bundles with `fba run`.
Each app reports UID 1001, jail membership, internet off, no successful public
TCP connection, private-network denial and its own launch counter of 1.

Captured from an isolated Xvfb/xfce4-terminal session with private display
credentials. The disposable test used a temporary, helper-specific,
noninteractive doas rule; the rule, demo apps/data and display credentials were
removed afterward. User setup instructions retain native authentication.
No PF rules or forwarding settings were changed for this capture. Existing
Hello World UI data and its counter of 11 were retained.

This is a console-language demonstration, not a GUI/toolkit or production
sandbox security qualification.

## save-as-dialog.png

SHA-256: `853caf6371f8e926aa1b8fda95d75d59d467756d1b8017b458d7208d5ea068e4`.

Fresh native GTK chooser capture on 2026-12-30, FreeBSD 15.1-RELEASE amd64,
installed runtime 0.4.4 code and the Rust Hello World 0.4.0 sample. The sample
runs as ordinary UID 1001 under the separate offline test ID
`org.r-freebsd.SaveDemo`, in an isolated Wayland compositor with software graphics.
The host chooser runs as the same ordinary account. Its title names that app;
the selected location and files are synthetic test fixtures.

Captured directly from the native chooser window and its xfwm4 frame on an
isolated Xvfb display with private credentials. No image editing or mockup was
used. Keyboard Space/Escape, cancellation, existing-name refusal and a confirmed
new-file export were exercised. The final output contained the expected greeting,
was owned by UID 1001 with mode 0600, and had no leftover upload temporary files.

A temporary helper-specific noninteractive doas test rule was removed afterwards.
No PF rules or forwarding settings changed. This does not certify screen-reader
speech, physical hardware, arbitrary filesystem ACLs or Imagine itself; see
[SAVE-AS-VALIDATION.md](../SAVE-AS-VALIDATION.md).

## imagine/*.png

Actual native captures on 2026-12-30: FreeBSD 15.1-RELEASE amd64, FBA runtime
0.4.4, Imagine integration branch `work/freebsd-fba-export`, ordinary UID 1001
inside its kernel jail. The app uses isolated Wayland/software graphics; its
host chooser uses GTK 3. Captures came directly from the real window on a private
Xvfb display, with xfwm4 framing the host chooser. No image editing or mockups
were used. The chart is an original synthetic PNG made by the supplied fixture
script; it does not demonstrate AI generation.

`imagine-gallery.png` shows the selected private image; `imagine-save-dialog.png`
shows per-use host consent naming the requesting app; `imagine-saved.png` shows
its completed export; `imagine-save-denied.png` shows the disabled action after
revocation. The fixture's original PNG and exported PNG match exactly. Temporary
helper-only test authorization was removed; PF/forwarding were not changed.

- `imagine-gallery.png`: `fcc437df14f0c5cdac9bed776486c152bf337a5b823941f25177a56b0b4dc757`.
- `imagine-save-denied.png`: `d0ddcfd2a42a6949ae684873589991a518533e5ab0a5db331443511002282754`.
- `imagine-save-dialog.png`: `4203b5035fa230abbb069f28b454e821f516773647f720c6a7fe060828315a28`.
- `imagine-saved.png`: `b83ad94dc93dfa8b314b13f4d4aa4daf94e964ddaf8a9d601225ab0a17b93f36`.

See [Imagine qualification](../IMAGINE-VALIDATION.md) for precise checks and limits.
