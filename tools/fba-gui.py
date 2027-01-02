#!/usr/bin/env python3
"""Launch one app with private display, filtered buses and explicit desktop mediation."""
import json
import os
from pathlib import Path
import pwd
import re
import resource
import secrets
import selectors
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time

PREFIX = Path(__file__).resolve().parent.parent
STOP_SECONDS = 30  # The helper gives the app 5 seconds, then removes its jail.


def stop(process):
    if process is None:
        return
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait(timeout=5)


def desktop_process(arguments, **options):
    return subprocess.Popen([str(PREFIX / "libexec/fba-session-child"), *arguments],
                            start_new_session=True, **options)


def ready(process, condition, message, seconds=15):
    deadline = time.monotonic() + seconds
    while not condition():
        if process.poll() is not None:
            raise RuntimeError(message)
        if time.monotonic() >= deadline:
            raise RuntimeError(message + " (timed out)")
        time.sleep(0.05)


def session_config(helper, app_id):
    with selectors.DefaultSelector() as selector:
        selector.register(helper.stdout, selectors.EVENT_READ)
        if not selector.select(timeout=300):
            raise RuntimeError("Native authorization timed out")
    line = helper.stdout.readline(8193)
    if not line.startswith(b"FBA_SESSION ") or len(line) > 8192:
        raise RuntimeError("The authorized helper did not provide a session policy")
    policy = json.loads(line[len(b"FBA_SESSION "):])
    flags = ("wayland", "gpu", "file_open", "file_save", "notifications", "accessibility")
    if (not isinstance(policy, dict) or policy.get("id") != app_id
            or policy.get("uid") != os.getuid()
            or any(type(policy.get(flag)) is not bool for flag in flags)):
        raise ValueError("Invalid authorized session policy")
    mountpoint = policy.get("document_mount", "")
    document_id = policy.get("document_identity", "")
    if not isinstance(mountpoint, str) or not isinstance(document_id, str) or (mountpoint and (
            not policy["file_save"] or not re.fullmatch(r"/var/db/fba/documents/[A-Za-z0-9_-]+", mountpoint)
            or not re.fullmatch(r"[0-9a-f]{32}", document_id))):
        raise ValueError("Invalid authorized document mountpoint")
    return policy


def local_bus(address):
    if not isinstance(address, str) or not re.fullmatch(r"unix:path=/[^;,\n\x00]+(?:,guid=[0-9a-f]+)?", address):
        raise ValueError("A local Unix D-Bus address is required")
    return address


def bus_rules(accessibility=False, notifications=True):
    if not accessibility:
        base = "org.freedesktop.Notifications"
        path = "/org/freedesktop/Notifications"
        if not notifications:
            return []
        return [f"--call={base}={base}.{method}@{path}" for method in
                ("Notify", "CloseNotification", "GetCapabilities", "GetServerInformation")] + [
                    f"--broadcast={base}={base}.NotificationClosed@{path}",
                    f"--broadcast={base}={base}.ActionInvoked@{path}"]
    base = "org.a11y.atspi.Registry"
    # AT-SPI needs peer discovery, but only these Registry methods are callable.
    rules = ["--sloppy-names"]
    for member in ("EventListenerRegistered", "EventListenerDeregistered"):
        rules.append(f"--broadcast={base}=org.a11y.atspi.Registry.{member}@/org/a11y/atspi/registry")
    for member in ("Embed", "Unembed"):
        rules.append(f"--call={base}=org.a11y.atspi.Socket.{member}@/org/a11y/atspi/accessible/root")
    rules.append(f"--call={base}=org.a11y.atspi.Registry.GetRegisteredEvents@/org/a11y/atspi/registry")
    return rules


def a11y_address():
    if os.environ.get("AT_SPI_BUS_ADDRESS"):
        return local_bus(os.environ["AT_SPI_BUS_ADDRESS"])
    import gi
    from gi.repository import Gio, GLib
    connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    result = connection.call_sync("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress",
                                  None, GLib.VariantType.new("(s)"), Gio.DBusCallFlags.NONE, 10000, None)
    return local_bus(result.unpack()[0])


def proxy_bus(address, path, accessibility=False, notifications=True, a11y_status=False):
    command = PREFIX / "bin/xdg-dbus-proxy"
    rules = bus_rules(accessibility, notifications)
    if a11y_status:
        rules += [f"--call=org.a11y.Bus=org.freedesktop.DBus.Properties.{method}@/org/a11y/bus" for method in ("Get", "GetAll")]
        rules.append("--broadcast=org.a11y.Bus=org.freedesktop.DBus.Properties.PropertiesChanged@/org/a11y/bus")
    process = desktop_process([str(command), local_bus(address), str(path), "--filter", *rules])
    try:
        ready(process, path.exists, "The filtered D-Bus proxy could not start")
        path.chmod(0o600)
        return process
    except BaseException:
        stop(process)
        raise


def private_bus_config(socket):
    from xml.sax.saxutils import escape
    return f"""<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:path={escape(str(socket))}</listen>
  <auth>EXTERNAL</auth>
  <limit name="max_message_size">1048576</limit>
  <limit name="max_connections_per_user">32</limit>
  <limit name="max_names_per_connection">16</limit>
  <policy context="default">
    <allow send_destination="*" />
    <allow receive_sender="*" />
    <!-- GtkApplication registers its upstream name on this app-only bus. -->
    <allow own="*" />
    <deny own_prefix="org.freedesktop" />
    <deny own_prefix="org.a11y" />
    <allow own="org.freedesktop.portal.Desktop" />
    <allow own="org.freedesktop.Notifications" />
    <allow own="org.a11y.Bus" />
  </policy>
</busconfig>
"""


def start_xdg_portal(session, app_id, policy, processes):
    socket = session / "xdg-bus"
    with tempfile.NamedTemporaryFile(mode="w", prefix="fba-session-bus-") as config:
        config.write(private_bus_config(socket))
        config.flush()
        bus = desktop_process([str(PREFIX / "bin/dbus-daemon"), "--nofork", f"--config-file={config.name}"])
        processes.append(bus)
        ready(bus, socket.exists, "The app's private D-Bus session could not start")
        socket.chmod(0o600)
    (session / "documents").mkdir(mode=0o700)
    args = [str(PREFIX / "bin/python3"), str(PREFIX / "libexec/fba-xdg-portal.py"), app_id, str(session)]
    for flag in ("notifications", "accessibility"):
        if policy[flag]:
            args.append("--" + flag)
    if policy["file_open"]:
        args.append("--file-open")
    document_process = None
    if policy.get("document_mount"):
        home = Path(pwd.getpwuid(os.getuid()).pw_dir)
        store = home / ".local" / "share" / "fba-documents" / app_id / policy["document_identity"]
        if not home.is_absolute() or store.resolve().is_relative_to(Path("/var/db/fba").resolve()):
            raise RuntimeError("The document grants must stay outside jailed app storage")
        store.mkdir(mode=0o700, parents=True, exist_ok=True)
        entry = store.lstat()
        if not stat.S_ISDIR(entry.st_mode) or entry.st_uid != os.getuid() or entry.st_mode & 0o077:
            raise RuntimeError("The document grant directory must be private")
        document_process = desktop_process([str(PREFIX / "libexec/fba-xdg-documents"),
                                            str(store), policy["document_mount"]])
        processes.append(document_process)
        ready(document_process, lambda: os.path.ismount(policy["document_mount"]),
              "The private writable document filesystem could not start")
        args.extend(("--document-store", str(store)))
    portal = desktop_process(args, env=dict(os.environ, GTK_USE_PORTAL="0"))
    processes.append(portal)
    ready(portal, (session / "xdg-ready").is_file, "The app's XDG FileChooser could not start")
    return document_process, portal


def wait_for_app(helper, processes, document_process, xdg_portal):
    def end_session():
        failure = helper.stdout.readline(64)
        result = helper.wait(timeout=STOP_SECONDS)
        if failure == b"FBA_NETWORK_FAILED\n":
            raise RuntimeError("The app's Internet service closed unexpectedly")
        return result

    with selectors.DefaultSelector() as selector:
        selector.register(helper.stdout, selectors.EVENT_READ)
        while True:
            # The helper closes this pipe before unmounting documents during teardown.
            if selector.select(timeout=0.1) or helper.poll() is not None:
                return end_session()
            if document_process is not None and document_process.poll() is not None:
                if selector.select(timeout=0):
                    return end_session()
                stop(xdg_portal)
                processes.remove(xdg_portal)
                raise RuntimeError("The private writable document filesystem closed unexpectedly")
            if any(process.poll() is not None for process in processes if process is not document_process):
                if selector.select(timeout=0):
                    return end_session()
                raise RuntimeError("A private desktop service closed unexpectedly")


def has_render_node(dev=Path("/dev")):
    for path in sorted((dev / "dri").glob("renderD*")):
        if re.fullmatch(r"renderD[0-9]+", path.name):
            number = path.name.removeprefix("renderD")
            try:
                # drm-kmod publishes each render node as an alias of drm/<number>.
                if path.is_symlink():
                    if os.readlink(path) != "../drm/" + number:
                        continue
                    path = dev / "drm" / number
                fd = os.open(path, os.O_RDWR | os.O_NONBLOCK | os.O_NOFOLLOW)
            except OSError:
                continue
            os.close(fd)
            return True
    return False


def launch(app_id, desktop=False):
    if os.geteuid() == 0:
        raise ValueError("Launch the UI as your ordinary desktop account")
    if not re.fullmatch(r"org\.r-freebsd\.[A-Za-z0-9][A-Za-z0-9.-]*", app_id):
        raise ValueError("Invalid app ID")
    if not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
        raise ValueError("An active X11 or Wayland desktop is required")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    helper = None
    processes = []
    session = None
    compositor_work = None
    token = secrets.token_hex(16)
    state = Path("/var/db/fba/data") / str(os.getuid()) / app_id
    running = False
    previous_umask = os.umask(0o077)
    try:
        if desktop:
            command = [str(PREFIX / "bin/pkexec"), "--disable-internal-agent",
                       str(PREFIX / "libexec/fba-desktop-helper"), "launch"]
        else:
            command = [str(PREFIX / "bin/doas"), str(PREFIX / "libexec/fba-run-helper"), "--gui"]
        helper = subprocess.Popen([*command, token, app_id], stdout=subprocess.PIPE)
        # Policy arrives from the locked, authorized helper before any image code runs.
        policy = session_config(helper, app_id)
        running = True
        session = state / (("session-" if policy["wayland"] else "x11-") + token)
        session.mkdir(mode=0o700)
        if policy["wayland"]:
            compositor_work = Path(tempfile.mkdtemp(prefix="fba-compositor-", dir="/tmp"))
            config = compositor_work / "config"
            # Native file choosers need their title bar and dialog actions.
            config.write_text('xwayland disable\ndefault_border none\ndefault_floating_border none\nfocus_follows_mouse no\n')
            runtime_link = compositor_work / "runtime"
            runtime_link.symlink_to(session, target_is_directory=True)
            environment = dict(os.environ, XDG_RUNTIME_DIR=str(runtime_link),
                               SWAYSOCK=str(compositor_work / "control"),
                               WLR_BACKENDS="wayland" if os.environ.get("WAYLAND_DISPLAY") else "x11",
                               WLR_RENDERER="gles2" if policy["gpu"] and has_render_node() else "pixman")
            if environment.get("WAYLAND_DISPLAY") and not environment["WAYLAND_DISPLAY"].startswith("/"):
                runtime = os.environ.get("XDG_RUNTIME_DIR")
                if not runtime or not Path(runtime).is_absolute():
                    raise ValueError("The parent Wayland runtime directory must be absolute")
                environment["WAYLAND_DISPLAY"] = str(Path(runtime) / environment["WAYLAND_DISPLAY"])
            display = desktop_process([str(PREFIX / "bin/sway"), "--config", str(config)], env=environment)
            processes.append(display)
            socket = session / "wayland-1"
            ready(display, socket.exists, "The isolated Wayland compositor could not start")
            socket.chmod(0o600)
            if not (compositor_work / "control").is_socket() or any(
                    stat.S_ISSOCK(path.lstat().st_mode) and path.name != "wayland-1" for path in session.iterdir()):
                raise RuntimeError("The compositor control socket is not isolated")
        else:
            if not os.environ.get("DISPLAY"):
                raise ValueError("Legacy nested X11 requires an X11 desktop")
            authority = session / "authority"
            authority.touch(mode=0o600)
            subprocess.run([str(PREFIX / "bin/xauth"), "-f", str(authority)],
                           input=f"add :0 . {secrets.token_hex(16)}\n", text=True, check=True, stdout=subprocess.DEVNULL)
            entries = subprocess.check_output([str(PREFIX / "bin/xauth"), "-f", str(authority), "nlist"], text=True)
            subprocess.run([str(PREFIX / "bin/xauth"), "-f", str(authority), "nmerge", "-"],
                           input="\n".join("ffff" + entry[4:] for entry in entries.splitlines()) + "\n", text=True, check=True)
            with tempfile.TemporaryFile() as number:
                display = desktop_process([str(PREFIX / "bin/Xephyr"), "-displayfd", str(number.fileno()),
                    "-auth", str(authority), "-nolisten", "tcp", "-noreset", "-screen", "960x640",
                    "-extension", "MIT-SHM", "-title", "FBA — " + app_id],
                    pass_fds=(number.fileno(),))
                processes.append(display)
                ready(display, lambda: os.fstat(number.fileno()).st_size > 0, "The nested X server could not start")
                number.seek(0)
                value = number.read(32).strip()
                if not value.isdigit() or int(value) > 65535:
                    raise ValueError("Invalid nested display number")
            proxy = desktop_process([str(PREFIX / "bin/socat"), "UNIX-LISTEN:X0,fork,mode=0600",
                "UNIX-CONNECT:/tmp/.X11-unix/X" + value.decode("ascii")], cwd=session)
            processes.append(proxy)
            ready(proxy, lambda: (session / "X0").exists(), "The private X11 proxy could not start")
        if policy["notifications"] or policy["accessibility"]:
            processes.append(proxy_bus(os.environ.get("DBUS_SESSION_BUS_ADDRESS"), session / "bus", notifications=policy["notifications"], a11y_status=policy["accessibility"]))
        if policy["accessibility"]:
            processes.append(proxy_bus(a11y_address(), session / "a11y", accessibility=True))
        for flag, endpoint, arguments in (("file_open", "portal", []),
                                          ("file_save", "save-portal", ["--save"])):
            if policy[flag]:
                portal = desktop_process([str(PREFIX / "bin/python3"), str(PREFIX / "libexec/fba-portal.py"),
                                           app_id, str(session / endpoint), *arguments],
                                          env=dict(os.environ, GTK_USE_PORTAL="0"))
                processes.append(portal)
                ready(portal, lambda: (session / endpoint).exists(), "The file consent broker could not start")
        document_process = xdg_portal = None
        if policy["file_open"] or policy.get("document_mount"):
            document_process, xdg_portal = start_xdg_portal(session, app_id, policy, processes)
        if any(process.poll() is not None for process in processes):
            raise RuntimeError("A private desktop service stopped during setup")
        (session / "ready").touch(mode=0o600, exist_ok=False)
        print(f"FBA UI: {app_id} / UID {os.getuid()} / {'isolated Wayland' if policy['wayland'] else 'legacy nested X11'}", flush=True)
        return wait_for_app(helper, processes, document_process, xdg_portal)
    finally:
        if helper is not None and helper.stdout is not None:
            helper.stdout.close()
        if running:
            # The closed pipe asks the helper to stop the app. Keep its display and
            # file dialogs alive meanwhile so it can save its work.
            for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
                signal.signal(number, signal.SIG_IGN)
            try:
                helper.wait(timeout=STOP_SECONDS)
            except subprocess.TimeoutExpired:
                print("The app is taking too long to stop; closing its display", file=sys.stderr)
        for process in reversed(processes):
            stop(process)
        if helper is not None and helper.poll() is None:
            try:
                helper.terminate()
            except (PermissionError, ProcessLookupError):
                pass
            try:
                helper.wait(timeout=10)
            except subprocess.TimeoutExpired:
                print("FBA helper is still active; inspect the app jail before further changes", file=sys.stderr)
        if session is not None and (helper is None or helper.poll() is not None):
            shutil.rmtree(session)
        if compositor_work is not None:
            shutil.rmtree(compositor_work)
        os.umask(previous_umask)


def main():
    def cancelled(_signum, _frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, cancelled)
    signal.signal(signal.SIGHUP, cancelled)
    desktop = len(sys.argv) == 3 and sys.argv[2] == "--desktop"
    try:
        if len(sys.argv) != 2 and not desktop:
            raise ValueError("Usage: fba-gui.py <installed-app-id> [--desktop]")
        return launch(sys.argv[1], desktop=desktop)
    except KeyboardInterrupt:
        return 130
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"fba run: {error}", file=sys.stderr)
        if desktop and os.geteuid() != 0:
            import gi
            gi.require_version("Gtk", "3.0")
            from gi.repository import Gtk
            if Gtk.init_check()[0]:
                dialog = Gtk.MessageDialog(message_type=Gtk.MessageType.ERROR,
                                           buttons=Gtk.ButtonsType.CLOSE,
                                           text="Could not open the app")
                dialog.format_secondary_text(
                    f"{error}\nCheck that your desktop authorization agent is running.")
                dialog.run()
                dialog.destroy()
        return 1


if __name__ == "__main__":
    sys.exit(main())
