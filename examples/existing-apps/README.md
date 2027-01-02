# Bundle existing FreeBSD apps

These examples turn the binaries from the FreeBSD packages for Mousepad,
Galculator, and Evince into FBAs. They use the release and architecture of the
FreeBSD build machine. Work in a disposable FreeBSD VM for these examples and
install FBA using the [getting started guide](../../docs/GETTING-STARTED.md).

Install the apps and the desktop data used by the examples as an administrator.

```sh
pkg install mousepad galculator evince dejavu adwaita-icon-theme \
  hicolor-icon-theme shared-mime-info xkeyboard-config librsvg2-rust \
  gsettings-desktop-schemas
```

From the checkout, build as an ordinary user. The command below builds all three examples.
To build one app, use its command in the walkthrough below.

```sh
python3 examples/existing-apps/build.py ./dist
```

Review the generated metadata with `fba info ./dist/org.r-freebsd.Mousepad.fba`.
On your VM, use the administrator account to install these unsigned local
builds and launch from your ordinary desktop account.

```sh
# As the administrator
fba install --allow-unsigned ./dist/org.r-freebsd.Mousepad.fba
fba install --allow-unsigned ./dist/org.r-freebsd.Galculator.fba
fba install --allow-unsigned ./dist/org.r-freebsd.Evince.fba

# As an ordinary desktop user, one app at a time
fba run org.r-freebsd.Mousepad
fba run org.r-freebsd.Galculator
fba run org.r-freebsd.Evince
```

## Try the apps

### Mousepad

Build just Mousepad.

```sh
python3 examples/existing-apps/build.py ./dist mousepad
```

This creates `dist/org.r-freebsd.Mousepad.fba`. After installing that bundle,
run `fba run org.r-freebsd.Mousepad`.

Create a document and save it in the app's **Home** folder. Close the app,
reopen the document, and make another edit. Mousepad's built-in choosers use
private app storage.

![Mousepad showing a reopened text document on FreeBSD](../../docs/screenshots/freebsd-mousepad.png)

### Galculator

Build just Galculator.

```sh
python3 examples/existing-apps/build.py ./dist galculator
```

This creates `dist/org.r-freebsd.Galculator.fba`. After installing that bundle,
run `fba run org.r-freebsd.Galculator`.

Type `7 + 5 =` or use the buttons. The display should show `12`.

![Galculator displaying 12 on FreeBSD](../../docs/screenshots/freebsd-galculator.png)

### Evince

Build just Evince.

```sh
python3 examples/existing-apps/build.py ./dist evince
```

This creates `dist/org.r-freebsd.Evince.fba`. After installing that bundle,
run `fba run org.r-freebsd.Evince`.

Use **Open** to choose a PDF in FBA's file picker. Move to another page. If the
administrator has enabled [writable documents](../../docs/DESKTOP.md#standard-savefile-and-writable-documents),
use **Save As** to export a copy to a location you choose. The recipe includes
the PDF renderer.

![Evince on page two of a PDF opened through FBA’s file picker on FreeBSD](../../docs/screenshots/freebsd-evince.png)

All three apps request Wayland and run with Internet access off. Evince
requests approval to work with selected files. Mousepad and Galculator
require no host file permission.

The build script shows how to include app-owned data and generate a private
GTK schema cache. Check the installed package's layout when adapting it to
another release. Review every included package's notices and the corresponding
source distribution obligations before sharing a bundle.
