# Building Applications for FreeBSD

Use this guide when planning, implementing, reviewing, or packaging an application intended to run on FreeBSD. A feature request describes an outcome; it does not decide the product behavior, platform support, safety, or evidence needed to call the work complete.

## Coordinate before creating another application

The community exists to help people with related problems build and maintain fewer, better applications together. Before proposing a new repository or starting a substantial application:

- Read the organization [project catalog](PROJECTS.md), search its repositories and open issues, and look for existing FreeBSD ports or applications that solve a nearby problem.
- Start with the shared [application idea form](https://github.com/r-FreeBSD/.github/issues/new?template=application_idea.yml). Describe the user problem and workflow, related projects you found, and what is genuinely different. “I am not sure” is a useful answer; maintainers can help research and route the idea.
- Prefer joining, improving, documenting, or splitting work with an existing project when it can serve the need. A different implementation is justified when it serves a meaningfully different user, workflow, technical constraint, or maintenance boundary; explain that difference in the proposal.
- Discuss scope and ownership with interested contributors before creating a competing repository. Keep the catalog updated as projects form, merge, pause, or become unmaintained.

Do not treat the catalog as proof that no similar software exists. It is a community index; check upstream and the FreeBSD package collection as well.

## Licenses and code provenance

FreeBSD is distributed under permissive BSD licensing, but the FreeBSD source tree is not one blanket license. The FreeBSD Project documents that each individual source file has its own copyright and license, and its ports and documentation have separate licensing guidance. **Check the exact file's copyright, SPDX identifier, and license text before copying, modifying, or redistributing it.** A directory, project name, or operating-system license summary does not establish the terms for every file.

- Preserve copyright notices, license text, attribution, and required NOTICE files. Keep a record of the source and license for imported code, dependencies, fonts, icons, screenshots, and other assets. Do not use material with unclear origin or terms until they are resolved.
- Check licenses of dependencies and their transitive components for your intended use and distribution. “Open source,” “BSD,” or “permissive” does not mean “no conditions.” Some licenses require notices or source offers; some impose reciprocal source obligations or restrict combinations. Ask maintainers for help when obligations or compatibility are unclear.
- Choose the project license before accepting outside contributions and explain it in the README and contribution guide. Use an SPDX identifier in source files where practical. Do not change a license or imply that contributors granted rights they did not grant.
- New repositories created from the community starter use **MIT** by default. The starter offers only **MIT**, **Apache-2.0**, **BSD-2-Clause**, and **BSD-3-Clause** as community choices. MIT and BSD-2-Clause are short permissive licenses; BSD-3-Clause adds a non-endorsement condition; Apache-2.0 has additional terms, including express patent provisions and notice requirements. Read the chosen license before selecting it, and replace the starter `LICENSE` in the same change when choosing another option. Do not combine license texts or invent a variation.

This is practical project guidance, not a determination of legal compatibility. If you cannot establish the provenance or obligations of code or an asset, pause that reuse and ask for review.

## Start with the user and the product

Before coding, write down:

- Who will use this, what they are trying to do, and the main workflow from launch to completion.
- What the app must do in its first useful version, and what is explicitly out of scope.
- What users will see when there is no data, invalid input, a slow operation, a missing dependency, or an error.
- What information the app stores, where it stores it, how long it remains, and how users can export or remove it.
- How the user knows an action succeeded, failed, or is still running. Destructive or external actions need a clear preview or confirmation and a recoverable path where practical.

Prefer sensible, safe defaults over extra settings. Keep the interface understandable, keyboard usable, and consistent with the surrounding desktop. Avoid adding features that do not support the core workflow.

## Confirm the FreeBSD target

Do not assume that code which builds on Linux will work on FreeBSD. Identify the supported FreeBSD releases, CPU architectures, desktop environments, and installation method. Check the actual target before choosing APIs, dependencies, paths, service behavior, or package metadata.

- Prefer portable interfaces and existing project conventions. Isolate platform-specific behavior behind the smallest practical boundary.
- Check dependency support, licenses, native libraries, and build requirements on the target FreeBSD version. Avoid Linux-only APIs and assumptions about GNU userland, filesystem layout, service managers, or package tools.
- Use standard user directories and FreeBSD packaging conventions. Do not write user data into the application or system directories.
- Run the application as an ordinary user. Any privileged operation must be narrowly scoped, separately invoked, and use the platform's explicit authentication mechanism; never keep the whole GUI privileged.
- GUIs should follow the active FreeBSD desktop's appearance: use its theme colors, widget styles, and fonts, and respond to appearance changes when the toolkit supports it. Prefer native theme integration and system font settings over hard-coded palettes, control styling, or bundled fonts. If the target desktop or toolkit cannot expose a setting, use a restrained fallback that remains readable and accessible, and document the limitation. Do not override the user's theme or accessibility settings; preserve adequate contrast, visible focus, and legible scaling.
- Treat accessibility as a product requirement from the first design pass. Use semantic controls and accessible names, roles, states, and descriptions; keep a logical reading and focus order; support keyboard-only operation with visible focus and no keyboard traps; and provide text alternatives for meaningful icons, images, and status indicators. Do not use color alone to convey meaning. Support text and UI scaling, respect reduced-motion preferences where available, and ensure dialogs, errors, progress, and dynamic updates are announced accessibly. Prefer native controls and accessibility APIs supported by the target FreeBSD desktop and toolkit; document gaps rather than claiming unsupported assistive-technology support.
- Choose system integration by purpose, and confirm it is available in the target FreeBSD release and desktop session:
  - Use **PAM** only when the app itself must authenticate a user through the system's configured authentication stack (for example, a login or unlock flow). Use the platform-supported PAM interface and service configuration; do not read or store system password hashes, bypass PAM policy, or treat PAM as authorization for privileged work. Handle denial, unavailable modules, and cancellation safely.
  - Use the desktop **Secret Service / wallet** (such as KWallet where supported) for reusable credentials, tokens, or other secrets that the app needs to retain. Ask the user before saving credentials, retrieve them only when needed, and provide a way to forget them. If no compatible wallet is available, explain the limitation and avoid silently falling back to plaintext storage.
  - Use **polkit** for user-approved authorization of specific privileged operations when the target FreeBSD system and desktop provide a compatible polkit service and agent. Keep the privileged helper narrow, validate every request in the helper, and define explicit policy actions. Treat authorization as per-operation; never run the GUI as root or use polkit as a general-purpose privilege switch.
  - These facilities solve different problems: PAM authenticates identity, a wallet stores secrets, and polkit authorizes privileged actions. Do not substitute one for another. If a facility is absent or unsupported on the target, document that and choose a safe, explicit alternative rather than assuming Linux behavior.
- Document known platform gaps and the exact supported build and run path. Do not describe a platform as supported based on source inspection alone.

## Decide behavior before implementation

Turn the request into a short acceptance checklist that a user or reviewer can observe. Include the normal workflow and the important boundaries: empty state, invalid or missing input, cancellation, permission denial, unavailable services, interrupted work, and recovery after restart when relevant.

Keep the design proportional to the task. Reuse the codebase's established components and error handling. Preserve existing file formats, command-line interfaces, settings, and user data unless a migration is part of the request and has a tested recovery path. Do not silently overwrite, discard, or expose user data.

## Keep code small, clear, and deliberate

- Read the code you will touch and trace its callers, data flow, and existing tests before editing. Fix a shared root cause where possible instead of adding workarounds at each call site.
- Make the smallest complete change that satisfies the user-visible need. Follow existing project patterns and use dependencies or helpers already present before adding new ones.
- Prefer direct, readable control flow, clear names, and focused functions. Avoid clever shortcuts, speculative options, wrappers, layers, or abstractions that do not solve a current requirement.
- Keep validation, error handling, security, accessibility, and data-safety requirements even when they take more code. Do not trade correctness for fewer lines.
- Keep unrelated cleanup and rewrites out of feature changes. Update the callers, tests, documentation, and packaging that the change actually affects.
- Add comments to explain a non-obvious reason or constraint, not to narrate what the code already says. If a shortcut has a known limitation, document that limit and when it should be revisited.
- Before handing off, review the diff as a reader: can someone understand what changed, why it changed, how failures behave, and what evidence supports it?

## Security and privacy are product requirements

Treat files, network responses, command arguments, environment variables, IPC messages, and imported settings as untrusted input. Validate them at the boundary, bound sizes and time, and return useful errors instead of crashing or hanging.

- Before implementation, identify the assets to protect, trust boundaries, likely misuse or failure cases, and the impact if each boundary fails. Use that short threat assessment to guide the design and tests; do not add security machinery without a concrete threat it addresses.
- Request only the permissions and data the feature needs. Explain sensitive collection or external transmission in the user flow; do not send data unexpectedly.
- Keep credentials and private data out of logs, crash reports, screenshots, test fixtures, and exported diagnostics. Store secrets in the supported FreeBSD desktop wallet when available; do not invent cryptography or silently write secrets in plaintext. Explain any necessary fallback and its limits.
- Use safe file operations: respect user-selected paths, verify ownership and permissions for sensitive files, avoid following unexpected links where that could escape the intended area, and write important files atomically so interruption does not destroy the previous copy. Do not use predictable temporary names for sensitive data.
- Avoid shell interpolation for process execution. Use argument APIs, constrain executable paths and inputs, and handle timeouts and child-process failures. Do not build a privileged helper around arbitrary command execution.
- Keep network listeners, remote control, telemetry, and background services off unless the product explicitly requires them. If required, document the threat boundary, authentication, data flow, and lifecycle; bind locally when remote access is unnecessary and use encrypted, authenticated connections for network traffic.
- Use secure randomness from the operating system for tokens and identifiers that need unpredictability. Use maintained cryptographic libraries and standard protocols; never implement cryptographic primitives or weaken certificate verification to make a connection work.
- Make authentication and authorization explicit. Use PAM for system identity checks only when needed, and polkit for narrowly defined privileged actions only when supported by the FreeBSD target. Recheck authorization at the privileged boundary and fail closed when authentication, authorization, or required services are unavailable.
- Make security failures visible and recoverable without exposing secrets. Avoid leaking whether a sensitive account or credential exists when that distinction is not required by the workflow.
- Keep dependencies minimal and maintained. Review new dependencies for FreeBSD support, license, maintenance, and security advisories; pin or constrain versions using the project's established dependency process.
- Consider screen-reader labels, visible focus, keyboard operation, and contrast part of correctness, not polish.
- For GUI changes, verify the complete workflow by keyboard and inspect it with the target desktop's available screen reader or accessibility inspector when possible. Check focus order, accessible names and state, text scaling, contrast under the system theme, and error/status announcements. Record which FreeBSD desktop, toolkit, and assistive technology were actually checked; a build or widget-level test alone does not establish accessibility.

## Test the claims you make

Choose checks from the risk and the user-visible behavior. Add or update focused tests for new logic, edge cases, data handling, and regressions. Include malformed input, permission failures, cancellation, and interrupted writes where applicable. Test that secrets do not appear in logs or diagnostics and that privileged operations reject unauthorized or malformed requests. Use synthetic fixtures; do not commit personal or production data.

Before calling the work complete:

1. Run the relevant formatter, static checks, and focused tests available in the repository.
2. Build on FreeBSD, or state clearly that the build was only checked elsewhere.
3. Exercise the actual user workflow on the stated target when possible, including failure and recovery paths that matter to the feature.
4. For UI changes, inspect the running interface at useful display and text scales; check keyboard navigation, system theme behavior, and the accessibility items above.
5. For packages or installers, verify a clean install, launch as an ordinary user, upgrade or removal behavior when affected, and that files land in the expected locations.

Report what was checked and where: source-level tests, Linux build, FreeBSD build, FreeBSD runtime, desktop workflow, and package/install checks are different evidence. If a check could not be run, name it; do not imply it passed.

## Review and communicate

Keep changes focused. Before finishing, review the diff for unrelated edits, accidental secrets, generated files, license or attribution omissions, and changes to compatibility or stored data. Update user-facing help and packaging metadata when behavior or installation changes.

In the handoff, summarize the user-visible change, important design decisions, checks actually run, FreeBSD versions or environments covered, and remaining limitations. A feature is ready when its intended workflow works safely on its stated target and the evidence supports the claims made about it.
