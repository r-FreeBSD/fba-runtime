#!/usr/bin/env python3
"""Build three desktop bundles from stock packages on FreeBSD."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


APPLICATIONS = {
    "mousepad": ("Mousepad", "Text editor", False, False),
    "galculator": ("Galculator", "Desktop calculator", False, False),
    "evince": ("Evince", "PDF viewer", True, True),
}
SCHEMAS = Path("/usr/local/share/glib-2.0/schemas")
PIXBUF = Path("/usr/local/lib/gdk-pixbuf-2.0/2.10.0")


def package_version(package):
    return subprocess.check_output(["pkg", "query", "%v", package], text=True).strip()


def build(package, output):
    name, summary, file_open, file_save = APPLICATIONS[package]
    binary = f"/usr/local/bin/{package}"
    app_id = f"org.r-freebsd.{name}"
    desktop = {"file-open": file_open, "file-save": file_save}
    with tempfile.TemporaryDirectory(prefix="fba-stock-") as work:
        project = Path(work)
        resources = []

        def add(path, target=None):
            resources.append({"source": str(path), "target": target or str(path).lstrip("/")})

        add("/usr/share/locale/C.UTF-8/LC_CTYPE")
        add("/usr/local/share/xkeyboard-config-2")
        add(PIXBUF / "loaders.cache")
        for loader in ("libpixbufloader-png.so", "libpixbufloader_svg.so"):
            add(PIXBUF / "loaders" / loader)
        add("/usr/local/share/icons/hicolor/index.theme")
        for part in ("index.theme", "symbolic", "scalable"):
            add(f"/usr/local/share/icons/Adwaita/{part}")
        add("/usr/local/share/mime/mime.cache")
        for font in ("DejaVuSans.ttf", "DejaVuSansMono.ttf"):
            add(f"/usr/local/share/fonts/dejavu/{font}")
        data_packages = ["adwaita-icon-theme", "dejavu", "hicolor-icon-theme", "shared-mime-info",
                         "xkeyboard-config"]
        if package == "evince":
            data_packages.append("gsettings-desktop-schemas")
        for dependency in data_packages:
            notice = f"{dependency}-{package_version(dependency)}"
            add(f"/usr/local/share/licenses/{notice}", f"licenses/desktop-data/{notice}")

        fonts = project / "fonts.conf"
        fonts.write_text("""<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <dir>/usr/local/share/fonts/dejavu</dir>
  <cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
""")
        add(fonts, "usr/local/etc/fonts/fonts.conf")
        if package != "galculator":
            prefix = "org.xfce.mousepad" if package == "mousepad" else "org.gnome.Evince"
            schemas = project / "schemas"
            schemas.mkdir()
            patterns = [f"{prefix}*.gschema.xml", "org.gtk.Settings.*.gschema.xml"]
            if package == "evince":
                patterns.append("org.gnome.desktop.*.xml")
            for pattern in patterns:
                for source in SCHEMAS.glob(pattern):
                    shutil.copyfile(source, schemas / source.name)
            subprocess.run(["glib-compile-schemas", "--strict", str(schemas)], check=True)
            add(schemas / "gschemas.compiled", str(SCHEMAS / "gschemas.compiled")[1:])
        if package == "mousepad":
            add("/usr/local/share/gtksourceview-4")
        elif package == "galculator":
            add("/usr/local/share/galculator")
        else:
            add("/usr/local/share/evince")
            backends = Path("/usr/local/lib/evince/4/backends")
            add(backends / "pdfdocument.evince-backend")
            add(backends / "libpdfdocument.so")
        recipe = {
            "app": {
                "id": app_id, "name": name, "version": package_version(package),
                "summary": summary, "command": binary, "license_file": "licenses/application/LICENSE",
                "permissions": {"network": False, "filesystem": [], "devices": ["wayland"],
                                "desktop": desktop},
            },
            "build": {"package": package, "binary": binary, "resources": resources},
        }
        recipe_path = project / "fba.json"
        recipe_path.write_text(json.dumps(recipe))
        subprocess.run(["fba", "build", str(recipe_path), "--output", str(output / f"{app_id}.fba")],
                       check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("packages", nargs="*", metavar="PACKAGE",
                        help="mousepad, galculator, evince (defaults to all three)")
    args = parser.parse_args()
    for package in args.packages or APPLICATIONS:
        if package not in APPLICATIONS:
            parser.error(f"unknown example package: {package}")
        build(package, args.output)
