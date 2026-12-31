# Generate images in an FBA

An FBA can request image generation through a local Oqelith service. The
application can keep resulting images in its private storage and request
Save As to export them. Model files stay on the host.

| Permission | What it allows |
| --- | --- |
| `desktop.image-generation: true` | Text-to-image requests to the local Oqelith image broker. Without `gpu`, computation is CPU-only. |
| `devices: ["wayland", "gpu"]` | Optional GPU rendering and permission for Oqelith to choose GPU image computation. Availability and the host's device policies still apply. |
| `desktop.file-save: true` | A host Save As dialog for each export; no access to the chosen folder. |

Permissions are read from the installed manifest by the authenticated launch
helper. A bundle cannot grant itself access by setting an environment variable.
Review the manifest before installing or accepting an update. Restart the app
after changing its installed bundle to apply a permission change.

## Prepare the host

Install the FBA runtime with its root-owned `fba-image.py` broker. Run Oqelith's
`sharedai-daemon` and `sharedai-sd` as your ordinary desktop account. The daemon
must support CPU-only image requests for apps that lack a GPU grant. An
incompatible daemon rejects such requests.

Install and verify the image models separately using Oqelith's documented model
setup. The CPU profile uses `z-image-turbo-Q4_0` with its matching text encoder
and VAE. The automatic GPU profile can recommend `qwen-image-2512-Q4_K_M` when
suitable hardware and its model are available. Model licenses and disk/RAM/VRAM
requirements apply independently of the app bundle.

The portal uses the host desktop's `SHAREDAI_SOCKET`, or
`$XDG_RUNTIME_DIR/sharedai/ipc.sock`. Both ends must belong to the desktop user.
An explicit endpoint must be a local Unix socket. It is never a TCP service.
The portal does not start Oqelith, install models, download weights or open a
network connection. Start Oqelith before launching the app.

The host image worker's optional Vulkan build needs the FreeBSD Vulkan loader,
headers and `glslc` shader compiler. The build recognizes
`/usr/local/lib/libvulkan.so` and `/usr/local/include`. A CPU-only build remains
available with `OQELITH_SD_CPU_ONLY=1`. A missing GPU does not require changing
firewall policy or running the application as root.

## Request image generation

Enable `desktop.image-generation` in the app manifest. Leave `gpu` out of
`permissions.devices` to require CPU-only computation. Add `gpu` to permit
automatic accelerator selection and expose eligible render nodes when host
permissions allow. Window rendering and inference have separate hardware
requirements. Enable `desktop.file-save` separately to request an export
destination through the [Save As portal](SAVE-AS.md).

## What the boundary permits

The host runs an ordinary-user image broker for this app session and passes
only its private socket into the jail as `SHAREDAI_SOCKET`. The host's full
Oqelith control socket and model files are never mounted into the app.

The broker accepts only image defaults, a filtered image-model list,
text-to-image/logo generation and release of an image model used in this session.
It rejects chat, speech, host filenames, model registration/removal, shutdown,
editing/source images and other Oqelith operations. Prompts are limited to 2,000
characters, images to 64–1024 pixels per side, and sampling to 1–50 steps.
One generation per app session may run at a time; it has a 15-minute deadline.
Closing the app or cancelling closes the upstream request and cancels generation.
No prompts or image payloads are written to broker logs.

CPU-only requests start/reuse a CPU worker; an idle GPU worker is retired before
switching. A busy incompatible worker cannot satisfy a CPU-only request.
GPU grants permit automatic selection, not guaranteed acceleration. This is a
local service permission, independent of the app's network permission.

## Firewall and validation

This path uses Unix sockets only. It adds no PF/IPFW rules, NAT, forwarding,
VNET or host network exceptions. Existing host firewall and device policies
remain authoritative. A model download, if you choose one separately, uses the
host's existing network policy.

The overall runtime remains experimental and is not certified as a production sandbox.
