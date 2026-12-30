# Native image-generation validation

The dedicated test VM ran **FreeBSD 15.1-RELEASE amd64**, Rust 1.98.1 and
AppJail 5.11.0. Imagine and the host Oqelith service ran as ordinary account
`fbatest`, UID 1001. The VM has software graphics and no physical GPU.

## Real inference and export

The actual Imagine binary generated a **64 × 64**, **one-step** image using
`z-image-turbo-Q4_0`, through the FBA image broker, in **98.19 seconds**. The
worker was built from the pinned stable-diffusion.cpp submodule
`687915518efd69548965d24818f0d3bbbb903718` and its pinned ggml dependency.
Existing authorized local weights were copied into the test VM; no model was
downloaded through the app. Oqelith's normal registry/model validation remained enabled.

A test-only static launcher invoked Imagine's existing `--batch` command inside
the jail. Root-side process inspection attested UID 1001 and jail membership,
and observed `SHAREDAI_SD_BACKEND=CPU` on the real host image worker. The normal
UI bundle was then restored. The exact generated PNG was imported into a fresh
synthetic gallery for the visual/export check. No personal gallery was used.

The PNG is **6,722 bytes**, SHA-256
`ce6912dceeef0c4e6c5a1a15cad212c615ed06cad1eedc944645c0b7c53a03b1`.
The ordinary-user GUI exported identical bytes through the real host Save As
chooser. Keyboard cancellation created no file, an existing filename was refused
without altering it, and the successful new file was owned by UID 1001, mode
`0600`. No upload temporary file remained. The Save button was exposed through
AT-SPI and the completed-save status appeared beside it.

This small run checks the full execution path. It is not a quality benchmark,
a full-size GUI-generation timing, or a physical GPU performance measurement.

## Permissions and automated tests

- Oqelith protocol: **11 native tests passed**.
- Oqelith daemon: **58 passed, 2 ignored**. The added CPU-only request test passed.
- Imagine release tests: **35 passed, 1 ignored**. The existing separately
  configured live-service smoke test remains ignored; real inference was checked
  by the explicit jail workflow above.
- Installed FBA privileged suite: **23 passed, 2 skipped**. This covered jail
  lifecycle/isolation, authorization, absent-GPU fallback, explicit image/GPU
  manifests and Save As permission updates/rollback. The skipped tests require a
  separately provisioned PF fixture; the test did not provision one.
- Image portal: **10 native tests passed**, including real FreeBSD peer
  credentials, forbidden control operations, CPU defaults, filtered model lists,
  scoped release, cancellation, frame limits and missing-service failure. The
  metadata-version regression uses the SDK's version-1 model-list negotiation;
  image operations continue to require version 3.

Controlled service responses in policy tests are fixtures, not inference
results. The real worker run is recorded separately in the evidence below.

An installed GPU-permitted variant displayed **GPU allowed · CPU fallback**,
reached the CPU image service and ran with no render nodes on this VM. Revoking
`image-generation` removed the private image socket and displayed **Image
generation not permitted**; the separately granted Save As button remained enabled.

## Screenshots and evidence

These are direct native window captures, not mockups or edited images. The
Wayland application runs inside its private compositor, nested on an isolated
Xvfb display for capture. The Save As chooser runs outside the jail as UID 1001.
Temporary noninteractive test authorization was restricted to the launch helper;
the shipped setup still requires native authentication.

![Real generated PNG exported by the native Imagine FBA](images/imagine-generation/imagine-saved.png)

![GPU grant with CPU fallback on the GPU-less VM](images/imagine-generation/imagine-gpu.png)

![Generation permission revoked while Save As remains available](images/imagine-generation/imagine-generation-denied.png)

Structured records are under [evidence/image-generation](evidence/image-generation).
They distinguish actual inference, kernel identity, worker CPU policy, export
byte identity and UI permission states. Screenshot hashes are listed in
[the capture notes](images/imagine-generation/README.md).

Physical GPU acceleration, a Vulkan-enabled worker build, full-resolution
quality/performance, screen-reader speech and production sandbox security have
not been qualified by this run. The native worker used the CPU build because
`glslc` was absent. Host GPU/device policy still applies when hardware is present.

## Package and host-policy preservation

The complete final native `make test` passed, including repeated ordinary-user
DESTDIR staging. Runtime package **0.5.0** installed and passed `pkg check -s`.
The root-owned, mode-0444 image broker, guide and screenshots were present in
the package. Both source patch sets applied cleanly to their documented bases.

The final preservation snapshot exactly matched the baseline: `/etc/pf.conf`,
shared AppJail configuration/content, interfaces, mounts and the pre-existing
Hello World counter (**11**) were unchanged. PF remained unloaded, forwarding
remained **0**, no test jail remained and the temporary test doas policy was
removed. Only the fresh Imagine test installation/data was removed. These
checks do not establish active-PF behavior; the separate PF fixture tests were
explicitly skipped.
