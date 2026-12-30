# Build an FBA in your language

These console samples show how to build, install and run an FBA on FreeBSD.
For a first run with screenshots and an explanation of the output, use
[Get started with FBA](../../docs/GETTING-STARTED.md).
The existing [Rust/egui sample](../hello-ui/README.md) demonstrates a desktop UI.
Each console recipe starts with **internet off, no host filesystem access and
no device access**. They use the same runtime and permission checks as the UI.

| Language | Source and instructions | Build dependency |
| --- | --- | --- |
| Zig | [Hello Zig](../hello-zig/README.md) | `zig015` (tested 0.15.2) |
| Go | [Hello Go](../hello-go/README.md) | `go` |
| Java | [Hello Java](../hello-java/README.md) | `openjdk21` |
| Objective-C | [Hello Objective-C](../hello-objective-c/README.md) | `libobjc2`, base Clang |

Install the [FBA host runtime](../../README.md#build-and-install-the-host-runtime)
first. Install a compiler only on the machine that builds the bundle. A person
running the finished FBA does not need that compiler. Build as an ordinary
account on the intended FreeBSD release and architecture. Use a writable repository checkout.
The host package also installs source copies
under `/usr/local/share/examples/fba-runtime`; copy that tree to a writable
location before building, and use `hello-go/fba.json` rather than
`examples/hello-go/fba.json` when working from that tree (likewise for the other
languages). Make your copied recipe writable before editing permissions.
Keep the `languages` directory beside the individual sample directories: Zig and
Objective-C share its small FreeBSD API probe. Java and Go use their own socket
and persistence APIs.

Each sample prints its language, user ID, whether it is running in a jail,
whether internet is granted, whether the test connection worked, and a saved
launch count. It is designed to start inside FBA rather than as a standalone
host program. The Java native launcher reads UID/jail status
before `exec` and passes those values to the JVM; credentials and jail membership
are retained by `exec`. These examples run in a terminal. They do not test
graphical toolkits.

## What launching does

Launching attempts a TCP connection to `1.1.1.1:443` and checks that the private
jail gateway and link-local metadata address are unreachable. No application data
or HTTP request is sent. With network off these attempts remain disconnected;
with an explicit internet grant the public connection can leave the host if
host policy allows it. The samples also check that host PF and the synthetic host
canary path are hidden, and update `counter` in the private app home.

Expected default output resembles:

```text
language=Go uid=1001 jailed=1 network=none tcp=0 private=denied counter=1
```

The UID is your account's UID, and the counter increases on subsequent launches.
State is separate for every app and user. Update, rollback and uninstall retain
that state. Uninstall removes the installed image; deleting user data is a
separate administrative operation after backup.

## Demonstrate an internet grant

First have the host administrator qualify the existing policy using
[NETWORK.md](../../docs/NETWORK.md). Do not replace firewall rules with a demo
ruleset or enable forwarding just to make a sample run.

1. In the chosen sample's `fba.json`, change `app.version` to `1.0.1` and
   `app.permissions.network` to `true`.
2. Rebuild with that language's documented command. Inspect it with `fba info`.
3. As administrator, run `fba update --allow-unsigned <bundle>` for this local
   development example.
4. Launch as your ordinary account. `network=internet tcp=1` indicates the host
   allowed the connection. `tcp=0` is valid when the host denies it.
5. To revoke access, publish another version with `network: false`, or roll back
   to the offline revision with `fba rollback <app-id>`.

FBA does not add pass rules, reload host policy or change forwarding. Unsupported
host policies refuse internet launch. Granting permission never overrides a host
deny. A bundle update is an administrative permission decision; recipes cannot
change an already installed app's permission by themselves.

## Native acceptance tests

See [tests/README.md](../../tests/README.md#language-samples) for opt-in disposable
VM checks, including build/install/run, permission grant/revocation, rollback,
persistence, cleanup, host-policy preservation and actual host egress denial.
Native evidence and exact versions are recorded in
[LANGUAGE-VALIDATION.md](../../docs/LANGUAGE-VALIDATION.md).
