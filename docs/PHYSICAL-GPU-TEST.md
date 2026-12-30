# Qualify Imagine on a physical FreeBSD GPU

**Status: not yet run.** The existing native record proves CPU generation,
GPU-permission fallback and revocation on a GPU-less VM. It does not prove
physical GPU rendering or image computation. See
[the completed CPU qualification](IMAGE-GENERATION-VALIDATION.md).

A usable target is a FreeBSD machine with a supported physical GPU, or a test
VM with an exclusively assigned physical GPU and its required PCI functions.
A virtual display adapter, a software Vulkan implementation, the sidebar's
“GPU allowed” label, or a successful image alone is not acceleration evidence.
Do not take a device away from a running desktop or another workload to perform
this test. Obtain a dedicated target or a separately approved maintenance window
with console/recovery access. Record and restore any temporary VM/device mapping.

## Record the target and preserve policy

Use a new test account/app installation and synthetic prompts and images. Keep
an existing user's gallery, app data, display session and model service intact.
Record FreeBSD release/architecture, GPU PCI identity, driver version, Oqelith
and Imagine source revisions, runtime package integrity, model identities and
hashes, and Vulkan loader/ICD/compiler versions. Useful read-only preflight:

```sh
uname -sr
uname -m
pciconf -lv
command -v vulkaninfo glslc
vulkaninfo --summary
pkg check -s fba-runtime
```

Run the Vulkan query as the ordinary desktop/service account. Confirm that it
lists the intended physical GPU; a CPU/software device does not qualify. Check
that the current image worker was actually built with Vulkan enabled. The
worker's CPU-only build warning is a failure of this hardware precondition.

Before starting, record `/etc/pf.conf`, enabled PF/IPFW rules and tables, IPv4
and IPv6 forwarding, shared AppJail configuration, interfaces, mounts and jails.
Use the host administrator's existing read-only inspection permissions. If a
firewall facility is absent/disabled, record that state; do not load or enable
it just to query it. Compare the same state after teardown. Never reload rules,
add NAT/allow rules, flush states or enable forwarding for this test: generation
uses the private Unix-socket portal and the FBA recipe keeps networking off.

## Exercise the same app with separate grants

Use the [Imagine recipe](../examples/imagine/fba.json) and
[image permission guide](IMAGE-GENERATION.md). Keep networking off and filesystem
grants empty in every variant. Review `fba info` before installing each variant,
restart between permission changes, and use the existing native authorization
policy. Run the GUI, compositor, image broker and Oqelith service as ordinary
users; only the narrow jail setup helper is privileged.

| Variant | Required observation |
| --- | --- |
| Image generation on, GPU off | CPU-only worker, no app render nodes; a real image completes. The broker must reject the GPU-model request. |
| Image generation on, GPU on | Physical-device execution is independently observed during real generation, with permitted render nodes only when available to the caller. |
| GPU on, image generation off | Image socket absent; generation unavailable. The app cannot connect to the host's unrestricted Oqelith socket or model folders. |
| GPU grant removed and app restarted | Subsequent generation is CPU-only, including after a prior GPU worker was cached. A GPU environment override must not bypass the restriction. |
| GPU unavailable | Visible CPU fallback or a bounded, actionable failure; no device-policy or firewall exception is created. Do not remove an in-use physical device to simulate this case. |

Use a separately provisioned host Oqelith service and verified local weights.
The current automatic GPU image profile has different hardware/model requirements
from the CPU profile; follow the service's reported recommendation. Failure to
meet its requirements is not a GPU pass. Start with one bounded image, then test
cancellation and a subsequent successful request. Record model, dimensions,
steps, seed when available, elapsed time and output hash for each run.

## Prove computation and rendering independently

Correlate the actual `sharedai-sd` worker PID and ordinary UID with the physical
GPU device identity. Record backend/load diagnostics together with supported
hardware activity/memory readings during generation, and the worker's device
access. Use the vendor/driver's read-only FreeBSD diagnostics; do not substitute
Linux-only metrics or reset the device. A backend label or an open device alone
can reflect probing rather than computation. If execution cannot be attested,
record **unverified**, even if generation succeeds.

Verify the FBA app's kernel jail/UID identity and rendering separately from the
host inference worker. Window rendering on a GPU does not prove GPU inference,
and GPU inference through the broker does not prove accelerated window rendering.
The hardware and driver requirements for these two paths can differ.

## Capture and report

Capture actual FreeBSD windows showing the generated image, GPU-permitted state,
revoked generation state and host Save As confirmation. Export the generated PNG
and compare its complete bytes/hash; check cancellation, existing-name refusal,
owner and mode. Keep desktop secrets and personal files out of the captures.

Commit the exact test environment, permission matrix results, backend/device
attestation, image and screenshot hashes, failures/skips and pre/post policy
comparison. Distinguish real hardware results from the earlier CPU and software
fallback evidence. A failed or unavailable hardware prerequisite must remain an
explicit limitation; do not replace it with a mock image or a software-device pass.
