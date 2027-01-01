#!/usr/bin/env python3
"""Package a trusted native FreeBSD application from source or an installed package."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile


def image_path(image, relative):
    path = PurePosixPath(relative)
    if (not relative or path.is_absolute() or ".." in path.parts or str(path) == "."
            or "\\" in relative or any(ord(c) < 32 for c in relative)
            or path.parts[0].startswith(".fba-") or path.parts[0] == "manifest.json"
            or str(path).startswith("dev/")):
        raise ValueError(f"Unsafe or reserved image path: {relative}")
    return image.joinpath(*path.parts)


def copy_file(source, target):
    source = Path(source)
    if not source.is_file():
        raise ValueError(f"Required regular file is missing: {source}")
    if target.exists() or target.is_symlink():
        raise ValueError(f"Duplicate image destination: {target}")
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    target.chmod(0o755 if os.access(source, os.X_OK) else 0o644)


def resource_files(project, resources):
    files = []
    for resource in resources:
        image_path(Path("."), resource["target"])
        source = project / resource["source"]
        if source.is_dir() and not source.is_symlink():
            root = source.resolve(strict=True)
            for entry in sorted(source.rglob("*")):
                if entry.is_symlink() and (entry.is_dir() or not entry.resolve(strict=True).is_relative_to(root)):
                    raise ValueError(f"Resource alias leaves its tree or names a directory: {entry}")
                if entry.is_dir():
                    continue
                if not entry.is_file():
                    raise ValueError(f"Resource is not a regular file: {entry}")
                files.append((entry, str(PurePosixPath(resource["target"]) / entry.relative_to(source))))
        else:
            files.append((source, resource["target"]))
    return files


def dependencies(binary):
    result = subprocess.run(["ldd", str(binary)], capture_output=True, text=True,
                            timeout=60)
    output = result.stdout + result.stderr
    if "not found" in output:
        raise ValueError(f"Unresolved shared library for {binary}:\n{output}")
    if result.returncode:
        if "not a dynamic executable" in output or "not a dynamic ELF executable" in output:
            return []
        raise ValueError(f"Cannot inspect shared libraries for {binary}:\n{output}")
    return [Path(path) for path in re.findall(r"=>\s+(/\S+)\s+\(", output)]


def native_libraries(binary, extras):
    files = {Path("/libexec/ld-elf.so.1")}
    for entry in [binary, *extras]:
        entry = Path(entry)
        if not entry.is_file():
            raise ValueError(f"Missing executable or dynamically loaded library: {entry}")
        files.update(dependencies(entry))
    files.update(map(Path, extras))
    for path in files:
        if not str(path).startswith(("/lib/", "/usr/lib/", "/usr/local/", "/libexec/")):
            raise ValueError(f"Library is outside the supported FreeBSD runtime prefixes: {path}")
    return sorted(files)


def copy_libraries(image, libraries):
    # Mesa exposes several driver names for one shared object.
    canonical = set()
    for source in libraries:
        resolved = source.resolve(strict=True)
        if not str(resolved).startswith(("/lib/", "/usr/lib/", "/usr/local/", "/libexec/")):
            raise ValueError(f"Resolved library is outside runtime prefixes: {resolved}")
        target = image_path(image, str(resolved)[1:])
        if resolved not in canonical:
            copy_file(resolved, target)
            canonical.add(resolved)
    for source in libraries:
        resolved = source.resolve(strict=True)
        if source == resolved:
            continue
        target = image_path(image, str(source)[1:])
        if target.exists() or target.is_symlink():
            raise ValueError(f"Duplicate library alias: {source}")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.symlink_to(os.path.relpath(image_path(image, str(resolved)[1:]), target.parent))


def package_licenses(image, libraries, app_package=None, rust=False):
    packages = {app_package} if app_package else set()
    for library in libraries:
        if str(library).startswith("/usr/local/"):
            result = subprocess.run(["pkg", "which", "-q", str(library.resolve())],
                                    capture_output=True, text=True, check=True)
            packages.add(result.stdout.strip())
    if rust:
        packages.add(subprocess.check_output(["pkg", "query", "%n-%v", "rust"], text=True).strip())
    records = []
    for package in sorted(packages):
        source = Path("/usr/local/share/licenses") / package
        if not source.is_dir():
            raise ValueError(f"Package license notices are unavailable: {package}")
        target = "licenses/application" if package == app_package else f"licenses/native/{package}"
        shutil.copytree(source, image / target)
        records.append(subprocess.check_output(["pkg", "query", "%n %v %o %L", package], text=True).strip())
    if rust:
        copy_file(Path("/usr/local/share/doc/rust/COPYRIGHT-library.html"),
                  image / "licenses/rust-stdlib-COPYRIGHT.html")
    copyright_file = Path("/COPYRIGHT")
    if not copyright_file.is_file():
        raise ValueError("FreeBSD /COPYRIGHT is required for bundled base files")
    copy_file(copyright_file, image / "licenses/FreeBSD-COPYRIGHT")
    return records


def rust_licenses(project, image):
    if not (project / "Cargo.toml").is_file():
        return []
    host = subprocess.check_output(["rustc", "-vV"], text=True).split("host: ", 1)[1].splitlines()[0]
    metadata = json.loads(subprocess.check_output(
        ["cargo", "metadata", "--locked", "--format-version", "1", "--filter-platform", host], cwd=project, text=True))
    records = []
    for package in metadata["packages"]:
        if package["source"] is None:
            continue
        root = Path(package["manifest_path"]).parent
        notices = [path for path in root.rglob("*") if path.is_file() and any(
            token in path.name.upper() for token in ("LICENSE", "LICENCE", "COPYRIGHT", "NOTICE", "OFL"))]
        destination = image / "licenses/rust" / f"{package['name']}-{package['version']}"
        if not notices and package["license"] == "CC0-1.0":
            copy_file(Path(package["manifest_path"]), destination / "LICENSE-declaration.toml")
        elif not notices and not destination.is_dir():
            raise ValueError(f"Rust dependency lacks notices: {package['name']}; provide pinned upstream notices as build.resources")
        for source in notices:
            copy_file(source, destination / source.relative_to(root))
        records.append({key: package[key] for key in ("name", "version", "license", "source", "repository")})
    copy_file(project / "Cargo.lock", image / "licenses/rust/Cargo.lock")
    return records


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_archive(image, output):
    with output.open("wb") as raw, gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as compressed:
        with tarfile.open(fileobj=compressed, mode="w|", format=tarfile.PAX_FORMAT) as archive:
            for source in sorted(image.rglob("*")):
                entry = archive.gettarinfo(str(source), str(source.relative_to(image)))
                entry.uid = entry.gid = 0
                entry.mtime = max(1, int(entry.mtime))
                entry.uname, entry.gname = "root", "wheel"
                if entry.isfile():
                    with source.open("rb") as stream:
                        archive.addfile(entry, stream)
                else:
                    archive.addfile(entry)


def build(recipe_path, output=None):
    if platform.system() != "FreeBSD":
        raise ValueError("FBA compilation must run on the target FreeBSD release and architecture")
    if os.geteuid() == 0:
        raise ValueError("Build app source as an ordinary user, in an isolated build environment")
    recipe_path = recipe_path.resolve(strict=True)
    project = recipe_path.parent
    recipe = json.loads(recipe_path.read_text())
    if not isinstance(recipe, dict) or not isinstance(recipe.get("app"), dict) or not isinstance(recipe.get("build"), dict):
        raise ValueError("The recipe requires app and build objects")
    app, config = recipe["app"], recipe["build"]
    if not all(isinstance(app.get(key), str) for key in ("id", "command")):
        raise ValueError("app.id and app.command must be strings")
    if not isinstance(config.get("binary"), str) or not config["binary"]:
        raise ValueError("build.binary must name the compiled executable")
    if not isinstance(config.get("libraries", []), list) or any(not isinstance(path, str) for path in config.get("libraries", [])):
        raise ValueError("build.libraries must be an array of native library paths")
    resources = config.get("resources", [])
    if not isinstance(resources, list) or any(not isinstance(item, dict) or not all(isinstance(item.get(key), str) for key in ("source", "target")) for item in resources):
        raise ValueError("build.resources requires source and target strings")
    command = config.get("command")
    package = config.get("package")
    if "package" in config:
        if not isinstance(package, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9+_.-]*", package):
            raise ValueError("build.package must name an installed FreeBSD package")
        if "command" in config or not Path(config["binary"]).is_absolute():
            raise ValueError("build.package requires an absolute build.binary and no build.command")
    elif not isinstance(command, list) or not command or any(not isinstance(arg, str) or not arg for arg in command):
        raise ValueError("build.command must be a nonempty argument array")
    if not re.fullmatch(r"org\.r-freebsd\.[A-Za-z0-9][A-Za-z0-9.-]*", app["id"]):
        raise ValueError("Invalid app ID")
    if not app["command"].startswith("/"):
        raise ValueError("app.command must be absolute inside the image")
    output = Path(output).resolve() if output else project / "dist" / (app["id"] + ".fba")
    output.parent.mkdir(parents=True, exist_ok=True)
    if command:
        print("Compile:", " ".join(command), flush=True)
        subprocess.run(command, cwd=project, check=True)
    binary = (project / config["binary"]).resolve(strict=True)
    app_package = None
    if package:
        app_package = subprocess.check_output(["pkg", "query", "%n-%v", package], text=True).strip()
        owner = subprocess.run(["pkg", "which", "-q", str(binary)], capture_output=True, text=True)
        if not app_package or owner.returncode or owner.stdout.strip() != app_package:
            raise ValueError(f"{binary} is not owned by the installed package {package}")
    with binary.open("rb") as stream:
        if stream.read(4) != b"\x7fELF":
            raise ValueError("The compiled application must be a native ELF executable")
    with tempfile.TemporaryDirectory(prefix=".fba-build-", dir=output.parent) as work:
        image = Path(work) / "image"
        image.mkdir()
        copy_file(binary, image_path(image, app["command"][1:]))
        files = resource_files(project, resources)
        declared = {}
        for source, target in files:
            destination = image_path(image, target)
            if destination in declared:
                raise ValueError(f"Duplicate resource destination: {target}")
            declared[destination] = source.resolve(strict=True)
        libraries = set(native_libraries(binary, config.get("libraries", [])))
        for source, target in files:
            with source.open("rb") as stream:
                if stream.read(4) == b"\x7fELF":
                    libraries.update(native_libraries(source, []))
        libraries = sorted(libraries)
        copy_libraries(image, [path for path in libraries
                              if declared.get(image_path(image, str(path)[1:])) != path.resolve(strict=True)])
        for source, target in files:
            copy_file(source, image_path(image, target))
        rust = [] if package else rust_licenses(project, image)
        packages = package_licenses(image, libraries, app_package,
                                    rust=not package and (project / "Cargo.toml").is_file())
        if "nested-x11" in app["permissions"]["devices"]:
            socket_dir = image_path(image, "tmp/.X11-unix")
            socket_dir.parent.mkdir(parents=True, exist_ok=True)
            socket_dir.symlink_to("/.fba-x11")
        manifest = dict(app, format="fba", format_version=1,
                        runtime={"release": platform.release(), "architecture": platform.machine()},
                        runtime_package_manifest="runtime-packages.json")
        (image / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        provenance = {"FreeBSD": platform.release(), "architecture": platform.machine(),
                      "native_packages": packages, "rust_crates": rust,
                      "libraries": [{"path": str(path), "sha256": sha256(path)}
                                    for path in libraries]}
        (image / "runtime-packages.json").write_text(json.dumps(provenance, indent=2) + "\n")
        candidate = Path(work) / "bundle.fba"
        write_archive(image, candidate)
        runtime = os.environ.get("FBA", str(Path(__file__).resolve().parent.parent / "bin/fba"))
        subprocess.run([runtime, "info", str(candidate)], check=True)
        os.replace(candidate, output)
    print(f"Built: {output}", flush=True)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipe", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        build(args.recipe, args.output)
    except KeyboardInterrupt:
        parser.exit(130, "fba build: cancelled\n")
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(1, f"fba build: {error}\n")


if __name__ == "__main__":
    main()
