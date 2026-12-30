# Hello World SDK and UI validation

This records the initial 0.1.1 demonstration. The current 0.2.0 internet/GPU
permission demonstration is documented in [ACCESS-VALIDATION.md](ACCESS-VALIDATION.md).

The example was built and exercised locally on **FreeBSD 15.1-RELEASE amd64**
in the disposable `freebsd-app-fba-test` VM, on 2026-12-30 UTC. These are native
FreeBSD results, not a Linux rendering or a generated UI mockup.

## Source to installed image

The build account was `fbatest`, UID 1001. The native toolchain was Rust/Cargo
1.98.1 with eframe/egui 0.34.3 pinned in `examples/hello-ui/Cargo.lock`.
`fba build examples/hello-ui/fba.json` ran the locked release build and assembled
an FBA containing the executable, its ELF loader and libraries, explicitly
listed dlopen libraries, X11 compose data, manifests, hashes, and license notices.
The bundle was validated with the runtime before replacing the output.

The development image was installed using the explicit `--allow-unsigned` flag.
Version 0.1.0 was subsequently updated to 0.1.1 with the same app ID. The saved
greeting count survived that image update. This was local development testing;
no key was silently enrolled and no public artifact was uploaded.

## Live UI checks

The app was launched using the ordinary account's `fba run org.r-freebsd.HelloUI`.
The display stack was a native FreeBSD Xvfb server, dedicated authenticated
Xephyr, private Unix socket proxy, and Mesa software rendering. The app ran in
its own VNET jail with no external interface. Process inspection showed
`hello-ui`, Xephyr, and socat running as UID 1001; only the fixed jail helper
used root privileges.

Recorded interaction results:

| Action | Result |
| --- | --- |
| Reopen after image update | Saved greeting count 1 |
| Click Say hello | Count 2, saved file updated |
| Tab, Shift+Tab, Space | Focused button activated; count 3 |
| Open How it works | Source-to-window explanation displayed |
| Click Close app | Graceful application teardown |
| Run the installed FBA again | Count remained 3 |
| Click Close app again | Launcher returned exit status 0 |

Jails, app mounts, Xephyr, and proxy processes were gone after the final close.
The persisted greeting file remained. A separate SIGTERM cancellation check
exercised frontend teardown. A temporary, test-only nopass doas policy was used
for automation and removed afterwards. The shipped sample policy requires
authentication; a real password prompt was not tested.

Actual window captures and machine-readable results are retained locally under
`dist/demo/`: before interaction, after mouse/keyboard interaction, the
explanation page, and reopening with count 3. They are not uploaded or part of
the tracked source. Each capture is a native GDK window screenshot, not artwork.
The local build artifact is `examples/hello-ui/dist/org.r-freebsd.HelloUI.fba`
in the VM, with a copy retained alongside the local handoff artifacts.

## Regression and packaging checks

The final run passed **12 native runtime/SDK integration tests, 7 SDK/frontend
unit tests, and 1 Rust persistence test**. Strict C compilation, Clang static
analysis, and workflow lint passed. The complete SDK package was built as an
ordinary user, inspected for root-owned files, installed, removed while app data
remained intact, and reinstalled. Its sample includes source and locked
dependencies, without build caches.

The runtime suite covers the existing authenticated lifecycle and sandbox
regressions. The SDK integration case additionally compiles C source as an
ordinary user, inspects the produced FBA, and checks that a failed compile keeps
the previous output. SDK unit checks cover archive layout, path boundaries,
missing libraries, duplicate outputs, and GUI privilege/input guards. The Rust
sample's unit test checks saved-state roundtrip and malformed-state rejection.
The exact final commands and results are recorded with the local validation
handoff; hosted Actions are a separate gate.

## Limits

This validates a software-rendered FreeBSD UI demonstration. It does not validate
physical GPU/display hardware, an actual X11 desktop's complete input/IME and
screen-reader behavior, Wayland, audio/camera devices, file/desktop portals,
filtered D-Bus, resource quotas, or other BSD kernels. The X11 proxy is a limited
first graphical transport and is not a production sandbox security claim.
Abrupt SIGKILL or host failure can still require cleanup of user display
processes and private session files. Follow the runtime's recovery guidance
before removing mounted images.
