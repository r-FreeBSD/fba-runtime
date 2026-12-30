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
