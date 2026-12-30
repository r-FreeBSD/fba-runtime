#!/usr/bin/env python3
"""Ordinary-user, per-app read-only file chooser. No caller-supplied host paths."""
import array
import ctypes
from collections import deque
import os
from pathlib import Path
import re
import socket
import stat
import sys
import threading


def peer_uid(connection):
    library = ctypes.CDLL(None, use_errno=True)
    function = getattr(library, "getpeereid", None)
    if function is not None:
        function.argtypes = [ctypes.c_int, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint)]
        function.restype = ctypes.c_int
        uid, gid = ctypes.c_uint(), ctypes.c_uint()
        if function(connection.fileno(), ctypes.byref(uid), ctypes.byref(gid)) != 0:
            code = ctypes.get_errno()
            raise OSError(code, os.strerror(code))
        return uid.value
    raise OSError("Unix peer credentials are unavailable")


def authorize_peer(connection):
    if peer_uid(connection) != os.getuid():
        raise PermissionError("A file request must come from the session's user")


def selected_file(path):
    path = Path(path)
    if not path.is_absolute() or len(path.parts) < 2 or ".." in path.parts:
        raise ValueError("The file chooser must supply an absolute local filename")
    parts = deque(path.parts[1:])
    directory = os.open("/", os.O_RDONLY | os.O_DIRECTORY | os.O_CLOEXEC)
    trusted_prefix, links = True, 0
    try:
        while len(parts) > 1:
            component = parts.popleft()
            try:
                next_directory = os.open(component, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC, dir_fd=directory)
            except OSError:
                entry = os.stat(component, dir_fd=directory, follow_symlinks=False)
                if not trusted_prefix or not stat.S_ISLNK(entry.st_mode) or entry.st_uid != 0 or links >= 8:
                    raise ValueError("Untrusted directory symlinks cannot be shared")
                # FreeBSD's root-owned /home link is safe; app-writable path components are not.
                target = Path(os.readlink(component, dir_fd=directory))
                if ".." in target.parts:
                    raise ValueError("Parent traversal in a directory link is unsupported")
                if target.is_absolute():
                    new_root = os.open("/", os.O_RDONLY | os.O_DIRECTORY | os.O_CLOEXEC)
                    os.close(directory)
                    directory = new_root
                    target = target.relative_to("/")
                parts.extendleft(reversed(target.parts))
                links += 1
                continue
            try:
                ownership = os.fstat(next_directory)
            except BaseException:
                os.close(next_directory)
                raise
            trusted_prefix = trusted_prefix and ownership.st_uid == 0 and not ownership.st_mode & 0o022
            os.close(directory)
            directory = next_directory
        selected = os.stat(parts[0], dir_fd=directory, follow_symlinks=False)
        if not stat.S_ISREG(selected.st_mode):
            raise ValueError("Only a regular file can be shared")
        fd = os.open(parts[0], os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW | os.O_CLOEXEC, dir_fd=directory)
        try:
            actual = os.fstat(fd)
            if not stat.S_ISREG(actual.st_mode) or (actual.st_dev, actual.st_ino) != (selected.st_dev, selected.st_ino):
                raise ValueError("Only a regular file can be shared")
            return fd
        except BaseException:
            os.close(fd)
            raise
    finally:
        os.close(directory)


def send_result(connection, status, fd=None):
    rights = [] if fd is None else [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [fd]))]
    payload = status + b"\n"
    if connection.sendmsg([payload], rights) != len(payload):
        raise OSError("Short portal response")


def serve(app_id, path):
    if os.geteuid() == 0:
        raise ValueError("The file consent broker must run as an ordinary user")
    if not re.fullmatch(r"org\.r-freebsd\.[A-Za-z0-9][A-Za-z0-9.-]*", app_id):
        raise ValueError("Invalid app ID")
    parent = path.parent.stat()
    if not stat.S_ISDIR(parent.st_mode) or parent.st_uid != os.getuid() or parent.st_mode & 0o077:
        raise ValueError("The portal needs a private session directory")
    import gi
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gtk, GLib
    Gtk.init([])
    listener = socket.socket(socket.AF_UNIX)
    listener.bind(str(path))
    path.chmod(0o600)
    listener.listen(4)

    def choose(event, result):
        dialog = Gtk.FileChooserNative.new(f"Share a file with {app_id}", None,
                                          Gtk.FileChooserAction.OPEN, "Share read-only", "Cancel")
        dialog.set_local_only(True)
        dialog.set_select_multiple(False)
        def response(_dialog, code):
            try:
                if code == Gtk.ResponseType.ACCEPT:
                    result["fd"] = selected_file(dialog.get_filename())
                    result["status"] = b"OK"
                else:
                    result["status"] = b"CANCEL"
            except (OSError, ValueError):
                result["status"] = b"ERROR"
            finally:
                dialog.destroy()
                event.set()
        dialog.connect("response", response)
        dialog.show()
        def timeout():
            if not event.is_set():
                dialog.emit("response", Gtk.ResponseType.CANCEL)
            return False
        GLib.timeout_add_seconds(300, timeout)
        return False

    def requests():
        while True:
            connection, _ = listener.accept()
            with connection:
                fd = None
                try:
                    connection.settimeout(5)
                    authorize_peer(connection)
                    request = connection.makefile("rb", buffering=0)
                    command = request.readline(16)
                    request.close()
                    if command != b"OPEN\n":
                        send_result(connection, b"ERROR")
                        continue
                    event, result = threading.Event(), {}
                    GLib.idle_add(choose, event, result)
                    event.wait()
                    fd = result.get("fd")
                    send_result(connection, result.get("status", b"ERROR"), fd)
                except (OSError, ValueError):
                    pass
                finally:
                    if fd is not None:
                        os.close(fd)
    threading.Thread(target=requests, daemon=True).start()
    Gtk.main()


if __name__ == "__main__":
    try:
        if len(sys.argv) != 3:
            raise ValueError("Usage: fba-portal.py <app-id> <private-socket>")
        serve(sys.argv[1], Path(sys.argv[2]))
    except (OSError, ValueError) as error:
        print(f"FBA file portal: {error}", file=sys.stderr)
        sys.exit(1)
