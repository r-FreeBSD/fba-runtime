#!/usr/bin/env python3
"""Ordinary-user file consent. Host paths come only from the host chooser."""
import array
import ctypes
from collections import deque
import errno
import os
from pathlib import Path
import re
import secrets
import socket
import stat
import sys
import threading
import time

MAX_SAVE_BYTES = 64 * 1024 * 1024
SAVE_SECONDS = 300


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


def selected_parent(path):
    if not isinstance(path, (str, os.PathLike)):
        raise ValueError("The file chooser must supply a local filename")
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
        return os.dup(directory), parts[0]
    finally:
        os.close(directory)


def selected_file(path):
    directory, name = selected_parent(path)
    try:
        selected = os.stat(name, dir_fd=directory, follow_symlinks=False)
        if not stat.S_ISREG(selected.st_mode):
            raise ValueError("Only a regular file can be shared")
        fd = os.open(name, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW | os.O_CLOEXEC, dir_fd=directory)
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


def selected_destination(path):
    directory, name = selected_parent(path)
    try:
        owner = os.fstat(directory)
        if owner.st_uid != os.getuid() or owner.st_mode & 0o022:
            raise ValueError("Choose a folder you own that others cannot write")
        require_mode_acl(directory)
        # shortcut: new files only; overwrites need a separate race-safe replacement protocol.
        try:
            os.stat(name, dir_fd=directory, follow_symlinks=False)
        except FileNotFoundError:
            return directory, name
        raise ValueError("Choose a new filename; existing files are never replaced")
    except BaseException:
        os.close(directory)
        raise


def require_mode_acl(fd):
    # Production brokers require FreeBSD peer credentials; other systems run unit tests only.
    if not sys.platform.startswith("freebsd"):
        return
    library = ctypes.CDLL(None, use_errno=True)
    library.acl_get_fd_np.argtypes = [ctypes.c_int, ctypes.c_int]
    library.acl_get_fd_np.restype = ctypes.c_void_p
    library.acl_is_trivial_np.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int)]
    library.acl_is_trivial_np.restype = ctypes.c_int
    library.acl_free.argtypes = [ctypes.c_void_p]
    library.acl_free.restype = ctypes.c_int
    for kind in (2, 4):  # FreeBSD sys/acl.h: ACL_TYPE_ACCESS, ACL_TYPE_NFS4.
        acl = library.acl_get_fd_np(fd, kind)
        if not acl:
            code = ctypes.get_errno()
            if code in (errno.EINVAL, errno.EOPNOTSUPP):
                continue
            raise OSError(code, "Could not check file permissions")
        try:
            trivial = ctypes.c_int()
            if library.acl_is_trivial_np(acl, ctypes.byref(trivial)) != 0:
                raise OSError(ctypes.get_errno(), "Could not check file permissions")
            if not trivial.value:
                raise ValueError("Save As currently requires ordinary permissions without extended ACLs")
        finally:
            library.acl_free(acl)


def receive(connection, count, deadline):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise TimeoutError("Save timed out")
    connection.settimeout(remaining)
    data = connection.recv(count)
    if not data:
        raise ConnectionError("Save disconnected")
    return data


def read_line(connection, limit, deadline):
    line = bytearray()
    while len(line) < limit:
        line.extend(receive(connection, 1, deadline))
        if line.endswith(b"\n"):
            return bytes(line)
    raise ValueError("Invalid portal command")


def save_result(connection, directory, name):
    """Publish a bounded, completed upload without replacing any existing entry."""
    temporary, fd = None, None
    deadline = time.monotonic() + SAVE_SECONDS
    try:
        send_result(connection, b"READY")
        length = read_line(connection, 12, deadline)
        if length == b"CANCEL\n":
            send_result(connection, b"CANCEL")
            return
        if not re.fullmatch(rb"(?:0|[1-9][0-9]{0,8})\n", length):
            raise ValueError("Invalid save length")
        remaining = int(length)
        if remaining > MAX_SAVE_BYTES:
            raise ValueError("Save exceeds 64 MiB")
        candidate = ".fba-save-" + secrets.token_hex(16)
        fd = os.open(candidate, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW | os.O_CLOEXEC,
                     0o600, dir_fd=directory)
        temporary = candidate
        require_mode_acl(fd)
        while remaining:
            data = receive(connection, min(65536, remaining), deadline)
            remaining -= len(data)
            view = memoryview(data)
            while view:
                written = os.write(fd, view)
                if written <= 0:
                    raise OSError("Short save write")
                view = view[written:]
        command = read_line(connection, 8, deadline)
        if command == b"CANCEL\n":
            send_result(connection, b"CANCEL")
            return
        if command != b"COMMIT\n":
            raise ValueError("Save was not committed")
        os.fsync(fd)
        # linkat is atomic and refuses an entry that appeared after user consent.
        os.link(temporary, name, src_dir_fd=directory, dst_dir_fd=directory, follow_symlinks=False)
        os.unlink(temporary, dir_fd=directory)
        temporary = None
        os.fsync(directory)
        send_result(connection, b"SAVED")
    except (OSError, ValueError):
        send_result(connection, b"ERROR")
    finally:
        if fd is not None:
            os.close(fd)
        if temporary is not None:
            os.unlink(temporary, dir_fd=directory)


def send_result(connection, status, fd=None):
    rights = [] if fd is None else [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [fd]))]
    payload = status + b"\n"
    if connection.sendmsg([payload], rights) != len(payload):
        raise OSError("Short portal response")


def handle_request(connection, save, ask):
    fd, destination = None, None
    try:
        connection.settimeout(5)
        authorize_peer(connection)
        command = read_line(connection, 16, time.monotonic() + 5)
        if command != (b"SAVE\n" if save else b"OPEN\n"):
            send_result(connection, b"ERROR")
            return
        result = ask()
        fd = result.get("fd")
        destination = result.get("destination")
        if destination is not None:
            save_result(connection, *destination)
        else:
            send_result(connection, result.get("status", b"ERROR"), fd)
    except (OSError, ValueError):
        pass
    finally:
        if fd is not None:
            os.close(fd)
        if destination is not None:
            os.close(destination[0])


def serve(app_id, path, save=False):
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
        dialog = Gtk.FileChooserNative.new(
            f"Save a new file from {app_id}" if save else f"Share a file with {app_id}", None,
            Gtk.FileChooserAction.SAVE if save else Gtk.FileChooserAction.OPEN,
            "Save new file" if save else "Share read-only", "Cancel")
        dialog.set_local_only(True)
        dialog.set_select_multiple(False)
        if save:
            dialog.set_current_name("export")
            dialog.set_current_folder(str(Path.home()))
        def response(_dialog, code):
            try:
                if code == Gtk.ResponseType.ACCEPT:
                    if save:
                        result["destination"] = selected_destination(dialog.get_filename())
                    else:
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
        def ask():
            event, result = threading.Event(), {}
            GLib.idle_add(choose, event, result)
            event.wait()
            return result
        while True:
            connection, _ = listener.accept()
            with connection:
                handle_request(connection, save, ask)
    threading.Thread(target=requests, daemon=True).start()
    Gtk.main()


if __name__ == "__main__":
    try:
        if len(sys.argv) not in (3, 4) or (len(sys.argv) == 4 and sys.argv[3] != "--save"):
            raise ValueError("Usage: fba-portal.py <app-id> <private-socket> [--save]")
        serve(sys.argv[1], Path(sys.argv[2]), save=len(sys.argv) == 4)
    except (OSError, ValueError) as error:
        print(f"FBA file portal: {error}", file=sys.stderr)
        sys.exit(1)
