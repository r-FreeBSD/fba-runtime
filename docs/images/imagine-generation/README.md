# Native Imagine image-generation captures

Direct window captures on FreeBSD 15.1-RELEASE amd64, ordinary UID 1001,
inside the FBA private Wayland compositor with software rendering. Xvfb provides
an isolated outer display for capture. The generated sailboat PNG is real
Oqelith CPU output, 64 by 64 pixels, one step. The gallery received the exact
output from Imagine's jailed batch workflow; no screenshot or model output was
edited. This checks execution and export, not full-resolution visual quality.

`imagine-saved.png` shows live service readiness, the CPU-only grant and a
completed export. `imagine-save-dialog.png` shows the ordinary-user host chooser.
`imagine-gpu.png` shows optional GPU permission with CPU fallback on this GPU-less
VM. `imagine-generation-denied.png` shows generation revoked while Save As stays
available. The test-specific noninteractive authorization was removed afterwards.

See [native validation](../../IMAGE-GENERATION-VALIDATION.md) for precise limits.

## SHA-256

- `imagine-gallery.png`: `1a3c9adceec54b4294e096a66dcbe3e9bfd67669771dd353ec78016e02cb2aa5`
- `imagine-generation-denied.png`: `263ceffc0b01028fa0449825b60d71f12a0623815eb2eddc495c60daace02f99`
- `imagine-gpu.png`: `0a108e26bb6c8914d8d33a1075b190a706b9ab10dcd66aa6f3b112695317be37`
- `imagine-initial.png`: `6d1a4560c1f7865f97c7bb8aef6f1422e972704dda0acee35d5d81d4694869b8`
- `imagine-save-dialog.png`: `5fb0c504c30718127e97b2c4443f6a747cc0de5ae6cbe851f89df946ec025867`
- `imagine-saved.png`: `f9f87060697b985e44ade2f0a2a8caa50f9952fc5b93fabbca83de2422e298fc`
