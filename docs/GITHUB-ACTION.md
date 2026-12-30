# Build your app as an FBA in GitHub Actions

Use the action from your existing application's repository. It checks out no
application source itself: your workflow checks out the app, then the action
uses your FBA recipe to compile it in a disposable FreeBSD build VM.

The initial target is **FreeBSD 15.1 amd64**, with an `ubuntu-latest` runner.
Application source compiles as an ordinary account inside the VM. The result is
an unsigned `.fba` bundle saved as a workflow artifact.

## Prepare your app

Add an FBA recipe to your app repository, usually named `fba.json`. Start with
one of the [language examples](../examples/languages/README.md).

The recipe needs:

- a compiler command and a native FreeBSD ELF executable;
- an app ID using the SDK's current `org.r-freebsd.*` format;
- an application license file and notices for bundled dependencies;
- the data, plugins and runtime files the app needs inside its bundle;
- explicit permissions, such as `network: false`, an empty filesystem list and
  an empty device list for an offline console app.

A Java app needs its runtime and a small native launcher, as shown in the
[Java sample](../examples/hello-java/README.md). Linux or macOS executables do
not become FreeBSD executables by placing them in an FBA.

The build command runs in the recipe's directory. Relative source and binary
paths are resolved there. The action's `recipe` input is relative to the
checked-out application repository.

## Add a workflow

Create `.github/workflows/fba.yml` in your app repository. This example builds a
Go app whose recipe is at the repository root:

```yaml
name: Build FBA

on:
  push:
  pull_request:
  workflow_dispatch:

permissions:
  contents: read

jobs:
  package:
    runs-on: ubuntu-latest
    steps:
      - name: Check out the app
        uses: actions/checkout@v4
        with:
          persist-credentials: false

      - name: Build the FBA
        id: fba
        uses: r-FreeBSD/fba-runtime@work/bsd-runtime-foundation
        with:
          recipe: fba.json
          packages: go
          artifact-name: my-app-fba
```

The branch reference above selects the development action. For a stable build
configuration, replace it with a reviewed full commit SHA from this repository.
Use trusted source and recipes. Do not combine untrusted pull-request code with
`pull_request_target`, secrets or write-capable credentials.

A workflow file describes what to run. Check the Actions run page to confirm
that the build succeeded before using its artifact.

## Choose inputs for your language

| Input | Default | What to provide |
| --- | --- | --- |
| `recipe` | `fba.json` | Recipe path inside your app checkout, such as `packaging/fba.json` |
| `packages` | Empty | FreeBSD package names separated by spaces; no URLs, ports paths or shell commands |
| `build-library-path` | Empty | Optional colon-separated FreeBSD library directories used during build/dependency inspection |
| `artifact-name` | `fba-bundle` | Name shown in the workflow run's artifact list |

Common compiler choices:

| App | Example `packages` value |
| --- | --- |
| C or C++ using the base compiler | Empty, plus any libraries your app needs |
| Zig sample | `zig015` |
| Go sample | `go` |
| Java sample | `openjdk21` |
| Objective-C sample | `libobjc2` |
| Rust app | `rust`, plus the app's native library dependencies |

These are build-time packages. Declare the files needed at launch in the recipe;
the action does not make the target user's host packages available inside the
app's jail.

For the supplied Java approach, add the JVM library directories explicitly:

```yaml
      - name: Build the Java FBA
        uses: r-FreeBSD/fba-runtime@work/bsd-runtime-foundation
        with:
          recipe: fba.json
          packages: openjdk21
          build-library-path: /usr/local/openjdk21/lib/server:/usr/local/openjdk21/lib
          artifact-name: my-java-app-fba
```

This path applies only to the build process. It does not change host library
configuration or an installed app's permissions.

Use one FBA action invocation per clean job. For several apps, use separate
jobs and distinct artifact names. The action reserves `.fba-action-sdk` and
`fba-artifacts` in the workspace and refuses to replace existing paths there.

## Download and inspect the bundle

Open a successful workflow run in GitHub's **Actions** tab and download the
artifact with the name you selected. It contains:

- `application.fba` — the built bundle;
- `application.fba.sha256` — its SHA-256 checksum;
- `build-info.json` — source/build details, the target, declared permissions and
  bundle information.

The action also exposes `bundle-path` (`fba-artifacts/application.fba`) to later
steps in the same runner workspace and `artifact-url` for the workflow artifact.
Artifact downloads follow GitHub's access and retention rules.

Inspect the downloaded FBA on the matching FreeBSD target:

```sh
fba info application.fba
```

A checksum detects changed bytes; it does not authenticate a publisher.
Before distributing the app, use the [signing and verification workflow](BUNDLES.md#publisher-signatures).
For your own local development bundle, an administrator can use the explicit
`--allow-unsigned` installation path in [Get started](GETTING-STARTED.md#install-and-run-the-sample).

## Permissions and limits

The action builds and uploads the bundle. It does not install or launch the app,
provision FBA networking, enable PF/forwarding, sign a release or publish a
GitHub Release. The app retains the permissions declared in its recipe.
Granting internet in a recipe never overrides the eventual host's firewall.
Build dependency downloads are separate from an installed app's permissions.

This action wrapper is newly authored. Consult the [current validation record](INSTALL-VALIDATION.md)
for observed local helper and hosted workflow results; a successful native app
build alone does not establish that the GitHub wrapper ran successfully. GUI,
GPU and desktop integration still need their own target-system tests.
