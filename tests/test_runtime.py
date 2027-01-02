"""Public CLI regressions; privileged cases require an explicit disposable-VM opt-in."""
import copy
import io
import hashlib
import json
import os
from pathlib import Path
import platform
import pwd
import shutil
import signal
import selectors
import shlex
import subprocess
import tarfile
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parent.parent
FBA = ROOT / "fba"
PRIVILEGED = os.environ.get("FBA_TEST_PRIVILEGED") == "1"


class RuntimeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="fba-tests-")
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)
        self.id = f"org.r-freebsd.FbaTest{os.getpid()}"
        self.manifest = {
            "format": "fba", "format_version": 1, "id": self.id,
            "name": "FBA test", "version": "1", "summary": "Synthetic fixture",
            "runtime": {"release": platform.release(), "architecture": platform.machine()},
            "command": "/app/probe", "license_file": "LICENSE",
            "permissions": {"network": False, "filesystem": [], "devices": []},
        }

    def cli(self, *args, success=True, **kwargs):
        result = subprocess.run([str(FBA), *map(str, args)], capture_output=True,
                                text=True, timeout=30, **kwargs)
        if success:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def bundle(self, name="app.fba", manifest=None, entries=(), probe=b"fixture"):
        path = self.work / name
        with tarfile.open(path, "w:gz") as archive:
            for filename, content, mode in [
                ("manifest.json", json.dumps(manifest or self.manifest).encode(), 0o644),
                ("app/probe", probe, 0o755), ("LICENSE", b"Synthetic test data\n", 0o644),
            ]:
                entry = tarfile.TarInfo(filename)
                entry.mode, entry.size = mode, len(content)
                archive.addfile(entry, io.BytesIO(content))
            for entry, content in entries:
                archive.addfile(entry, io.BytesIO(content) if content else None)
        return path

    def clean_app(self, appdir):
        jailname = "fba_" + appdir.name.removeprefix("org.r-freebsd.").replace(".", "_")
        subprocess.run(["/usr/sbin/jail", "-r", jailname], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, timeout=10)
        backend = Path("/var/db/fba/appjail/jails") / jailname
        mounts = subprocess.check_output(["mount", "-p"], text=True).splitlines()
        for line in sorted(mounts, key=lambda row: len(row.split()[1]), reverse=True):
            target = line.split()[1]
            if target.startswith(str(appdir) + "/") or target.startswith(str(backend) + "/"):
                subprocess.run(["/sbin/umount", target], check=True, timeout=10)
        if backend.exists():
            shutil.rmtree(backend)
        Path("/var/db/fba/sessions", jailname).unlink(missing_ok=True)
        if appdir.exists():
            shutil.rmtree(appdir)

    def clean_state(self, state):
        if not state.exists():
            return
        if Path("/usr/local/etc/fba/require-resource-limits").is_file():
            data = state.parent.parent
            parent = subprocess.check_output(["df", "-P", str(data)], text=True).splitlines()[-1].split()[0]
            dataset = f"{parent}/{state.parent.name}-{state.name}"
            mounted = subprocess.check_output(["df", "-P", str(state)], text=True).splitlines()[-1].split()[0]
            if mounted == dataset:
                subprocess.run(["zfs", "destroy", dataset], check=True, timeout=10)
                if state.exists():
                    state.rmdir()
                return
        shutil.rmtree(state)

    def test_host_policy_contract(self):
        check = self.work / "policy-check"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-I/usr/local/include",
                        "-L/usr/local/lib", "-o", str(check), str(ROOT / "tests/policy.c"),
                        "-lucl", "-larchive", "-lcrypto", "-ljail", "-lslirp"], check=True)
        subprocess.run([str(check)], check=True, capture_output=True)

    @unittest.skipUnless(PRIVILEGED and os.geteuid() == 0, "requires disposable FreeBSD VM and root-owned selection fixtures")
    def test_installed_selection_ownership_bounds_and_traversal(self):
        check = self.work / "selection-check"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-I/usr/local/include",
                        "-L/usr/local/lib", "-o", str(check), str(ROOT / "tests/selection.c"),
                        "-lucl", "-larchive", "-lcrypto", "-ljail", "-lslirp"], check=True)
        subprocess.run([str(check)], check=True, capture_output=True, timeout=15)

    @unittest.skipUnless(PRIVILEGED and os.geteuid() == 0 and
                         os.environ.get("FBA_TEST_RESOURCE_LIMITS") == "1",
                         "requires a disposable FreeBSD VM configured for FBA resource limits")
    def test_app_resource_pressure_leaves_sibling_and_host_responsive(self):
        data = Path("/var/db/fba/data")
        uid = pwd.getpwnam("nobody").pw_uid
        parent = subprocess.check_output(["df", "-P", str(data)], text=True).splitlines()[-1].split()[0]
        marker = Path("/usr/local/etc/fba/require-resource-limits")
        self.assertTrue(marker.is_file())
        self.assertEqual(subprocess.check_output(["sysctl", "-n", "kern.racct.enable"], text=True).strip(), "1")
        rules_before = subprocess.check_output(["rctl"], text=True)
        def firewall_snapshot():
            results = (subprocess.run(command, capture_output=True, timeout=5)
                       for command in [["pfctl", "-sr"], ["pfctl", "-sn"],
                                       ["sysctl", "-n", "net.inet.ip.forwarding"]])
            return [(result.returncode, result.stdout, result.stderr) for result in results]

        firewall_before = firewall_snapshot()
        ids = [self.id + "Pressure", self.id + "Sibling"]
        datasets = [f"{parent}/{uid}-{app_id}" for app_id in ids]
        for app_id, fixture in zip(ids, ["resource-probe.c", "probe.c"]):
            appdir = Path("/var/db/fba/apps") / app_id
            state = data / str(uid) / app_id
            self.assertFalse(appdir.exists())
            self.assertFalse(state.exists())

            self.addCleanup(self.clean_state, state)
            self.addCleanup(self.clean_app, appdir)
            probe = self.work / fixture.removesuffix(".c")
            subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-o", str(probe), str(ROOT / "tests" / fixture)], check=True, timeout=15)
            self.cli("install", "--allow-unsigned",
                     self.bundle(manifest=dict(self.manifest, id=app_id), probe=probe.read_bytes()))

        pressure_state = data / str(uid) / ids[0]
        self.assertFalse(pressure_state.exists())
        pressure_state.parent.mkdir(exist_ok=True, mode=0o755)
        # An existing plain directory must never become unmetered app storage.
        pressure_state.mkdir(mode=0o700)
        os.chown(pressure_state, uid, pwd.getpwnam("nobody").pw_gid)
        try:
            denied = self.cli("run", "--user", "nobody", ids[0], success=False)
            self.assertIn("quota-backed ZFS dataset", denied.stderr)
        finally:
            pressure_state.rmdir()
        subprocess.run(["zfs", "create", "-o", "quota=32M", "-o", f"mountpoint={pressure_state}",
                        datasets[0]], check=True, timeout=10)

        # RSS enforcement terminates the over-budget process. Give it a separate
        # run and start the sibling before allowing the resident pages to fault.
        resident_only = pressure_state / "resident-only"
        resident_only.touch()
        command = [str(FBA), "run", "--user", "nobody"]
        with subprocess.Popen([*command, ids[0]], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as resident:
            try:
                with selectors.DefaultSelector() as selector:
                    selector.register(resident.stdout, selectors.EVENT_READ)
                    self.assertTrue(selector.select(timeout=15))
                self.assertEqual(resident.stdout.readline(), b"resident-pressure-ready\n")
                with subprocess.Popen([*command, ids[1]], stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE) as sibling:
                    resident.stdin.write(b"x")
                    resident.stdin.flush()
                    subprocess.run(["dd", "if=/dev/zero", f"of={self.work / 'host-write'}",
                                    "bs=1m", "count=1"], check=True, capture_output=True, timeout=3)
                    result, error = sibling.communicate(timeout=10)
                    self.assertEqual(sibling.returncode, 0, result + error)
                    self.assertIn(b"jailed=1", result)
                result, error = resident.communicate(timeout=15)
                self.assertEqual(resident.returncode, 128 + signal.SIGKILL, result + error)
                print("resident-limit-hit", flush=True)
            finally:
                if resident.poll() is None:
                    resident.terminate()
                    resident.communicate(timeout=20)
        resident_only.unlink()

        with subprocess.Popen([str(FBA), "run", "--user", "nobody", ids[0]],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as pressure:
            try:
                markers = bytearray()
                with selectors.DefaultSelector() as selector:
                    selector.register(pressure.stdout, selectors.EVENT_READ)
                    for phase in ["process-limit-hit", "memory-limit-hit", "disk-limit-hit",
                                  "cpu-pressure-ready", "swap-limit-hit"]:
                        deadline = time.monotonic() + 25
                        while phase.encode() not in markers:
                            self.assertTrue(selector.select(max(0, deadline - time.monotonic())), markers)
                            block = os.read(pressure.stdout.fileno(), 4096)
                            if not block:
                                self.fail(markers.decode() + pressure.communicate(timeout=10)[1].decode())
                            markers.extend(block)
                        # Timed host file I/O and a second app launch while pressure remains.
                        subprocess.run(["dd", "if=/dev/zero", f"of={self.work / 'host-write'}",
                                        "bs=1m", "count=1"], check=True, capture_output=True, timeout=3)
                        sibling = subprocess.run([str(FBA), "run", "--user", "nobody", ids[1]],
                                                 capture_output=True, text=True, timeout=10)
                        self.assertEqual(sibling.returncode, 0, sibling.stdout + sibling.stderr)
                        self.assertIn("jailed=1", sibling.stdout)
                        self.assertIsNone(pressure.poll(), "pressure jail stopped before the sibling responded")
                        if phase != "cpu-pressure-ready":
                            pressure.stdin.write(b"x")
                            pressure.stdin.flush()
                tail, stderr = pressure.communicate(timeout=25)
                self.assertEqual(pressure.returncode, 0, markers + tail + stderr)
                print((markers + tail).decode(), end="", flush=True)
            finally:
                if pressure.poll() is None:
                    pressure.terminate()
                    pressure.communicate(timeout=20)

        self.assertEqual(subprocess.check_output(["zfs", "get", "-Hp", "-o", "value", "quota",
                                                  datasets[1]], text=True).strip(), str(1024 ** 3))
        self.assertEqual(subprocess.check_output(["rctl"], text=True), rules_before)
        sibling_jail = "fba_" + ids[1].removeprefix("org.r-freebsd.")
        existing_rule = f"jail:{sibling_jail}:maxproc:deny=12"
        subprocess.run(["rctl", "-a", existing_rule], check=True, timeout=5)
        try:
            denied = self.cli("run", "--user", "nobody", ids[1], success=False)
            self.assertIn("pre-existing RCTL rules", denied.stderr)
            self.assertIn(existing_rule, subprocess.check_output(["rctl"], text=True))
        finally:
            subprocess.run(["rctl", "-r", existing_rule], check=True, timeout=5)

        # Recreate the durable record and the rule from an interrupted launch.
        session = Path("/var/db/fba/sessions") / sibling_jail
        session.write_text(f"fba-session-3 {ids[1]} -1 0 1\n")
        subprocess.run(["rctl", "-a", f"jail:{sibling_jail}:maxproc:deny=64"], check=True, timeout=5)
        recovered = self.cli("run", "--user", "nobody", ids[1])
        self.assertIn("Cleaned up after an interrupted run", recovered.stderr)
        self.assertIn("jailed=1", recovered.stdout)
        self.assertEqual(subprocess.check_output(["rctl"], text=True), rules_before)
        self.assertEqual(firewall_snapshot(), firewall_before)

    def test_manifest_is_literal_data(self):
        self.manifest["name"] = "${FBA_TEST_LITERAL}"
        environment = dict(os.environ, FBA_TEST_LITERAL="expanded")
        self.assertIn("${FBA_TEST_LITERAL}", self.cli("info", self.bundle(), env=environment).stdout)

    def test_snapshot_replacement_and_extraction_finalization(self):
        check = self.work / "snapshot-check"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-I/usr/local/include",
                        "-L/usr/local/lib", "-o", str(check), str(ROOT / "tests/snapshot.c"),
                        "-lucl", "-larchive", "-lcrypto", "-ljail", "-lslirp"], check=True)
        subprocess.run([str(check), str(self.bundle()), str(self.work)], check=True, timeout=15)

    def test_gpu_permission_is_explicit_and_nodes_are_reserved(self):
        self.manifest["permissions"]["devices"] = ["gpu"]
        self.assertIn("GPU permission: render nodes", self.cli("info", self.bundle()).stdout)
        for path in ("dev/dri", "dev/dri/renderD128", "dev/dri/card0"):
            entry = tarfile.TarInfo(path)
            entry.mode, entry.size = 0o644, 1
            self.assertIn("reserved", self.cli("info", self.bundle(entries=[(entry, b"x")]), success=False).stderr)

    def test_desktop_permissions_fail_closed(self):
        self.manifest["permissions"]["devices"] = ["wayland"]
        for value in ({"file-open": "yes"}, {"file-save": "yes"}, {"session-bus": True}, {"notifications\x00hidden": True}, ["file-open"]):
            self.manifest["permissions"]["desktop"] = value
            self.cli("info", self.bundle(), success=False)
        self.manifest["permissions"]["desktop"] = {"file-open": True, "file-save": True, "notifications": True, "accessibility": True}
        self.assertIn("isolated Wayland", self.cli("info", self.bundle()).stdout)
        self.assertIn("file-save=ask", self.cli("info", self.bundle()).stdout)
        self.manifest["permissions"]["desktop"] = {"file-save": True}
        self.manifest["permissions"]["devices"] = ["wayland", "nested-x11"]
        self.cli("info", self.bundle(), success=False)
        self.manifest["permissions"]["devices"] = []
        self.cli("info", self.bundle(), success=False)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_AUTH_HELPER") == "1", "requires installed native supervisor")
    def test_desktop_supervisor_is_never_privileged(self):
        supervisor = "/usr/local/libexec/fba-session-child"
        root = subprocess.run([supervisor, "/usr/bin/id", "-u"], capture_output=True, text=True, timeout=5)
        self.assertNotEqual(root.returncode, 0)
        account = pwd.getpwnam("nobody")
        command = supervisor + " /usr/bin/id -u"
        child = subprocess.run(["su", "-m", "nobody", "-c", command], capture_output=True, text=True, timeout=5)
        self.assertEqual(child.returncode, 0, child.stderr)
        self.assertEqual(child.stdout.strip(), str(account.pw_uid))
        relative = subprocess.run(["su", "-m", "nobody", "-c", supervisor + " id"], capture_output=True, text=True, timeout=5)
        self.assertNotEqual(relative.returncode, 0)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_AUTH_HELPER") == "1",
                         "requires installed helper in a disposable FreeBSD VM")
    def test_save_portal_jail_permission_update_and_rollback(self):
        import importlib.util, resource, secrets, socket, time
        pressure = os.environ.get("FBA_TEST_BROKER_PRESSURE") == "1"
        spec = importlib.util.spec_from_file_location("save_broker", ROOT / "tools/fba-portal.py")
        portal = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(portal)
        account = pwd.getpwnam("nobody")
        self.work.chmod(0o755)
        exports = self.work / "exports"
        exports.mkdir(mode=0o700)
        os.chown(exports, account.pw_uid, account.pw_gid)
        appdir = Path("/var/db/fba/apps") / self.id
        state = Path("/var/db/fba/data") / str(account.pw_uid) / self.id
        self.assertFalse(appdir.exists())
        self.assertFalse(state.exists())
        self.addCleanup(self.clean_state, state)
        self.addCleanup(self.clean_app, appdir)
        if Path("/usr/local/etc/fba/require-resource-limits").is_file():
            # Include the persistent dataset in the before/after mount snapshots.
            data = state.parent.parent
            dataset = subprocess.check_output(["df", "-P", str(data)], text=True).splitlines()[-1].split()[0]
            state.parent.mkdir(mode=0o755, exist_ok=True)
            subprocess.run(["zfs", "create", "-o", "quota=1G", "-o", f"mountpoint={state}",
                            f"{dataset}/{state.parent.name}-{state.name}"], check=True, timeout=10)
        probe = self.work / "save-probe"
        subprocess.run(["cc", "-static", "-Wall", "-Wextra", "-Werror", "-o", str(probe),
                        *(["-DFBA_BROKER_PRESSURE"] if pressure else []),
                        '-DFBA_HOST_FILE="' + str(exports) + '"', str(ROOT / "tests/save-probe.c")], check=True)
        before = [subprocess.check_output(command) for command in
                  (["mount", "-p"], ["jls", "-n"], ["ifconfig", "-l"], ["devfs", "rule", "showsets"],
                   ["sysctl", "-n", "net.inet.ip.forwarding"])]
        pf_before = Path("/dev/pf").exists()
        disk_pf = Path("/etc/pf.conf").read_bytes() if Path("/etc/pf.conf").exists() else None
        self.manifest["permissions"]["devices"] = ["wayland"]
        self.manifest["permissions"]["desktop"] = {"file-save": True}
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()), umask=0o077)
        desktop = Path("/usr/local/share/applications") / f"fba-{self.id}.desktop"
        self.addCleanup(lambda: desktop.unlink(missing_ok=True) if desktop.is_symlink() else None)
        self.assertEqual(desktop.readlink(), appdir / "launcher.desktop")
        launcher = desktop.read_text()
        self.assertIn("Terminal=false\n", launcher)
        self.assertIn("Actions=About;\n", launcher)
        self.assertIn(f'[Desktop Action About]\nName=About\nExec="/usr/local/bin/fba" about --desktop {self.id}\n',
                      launcher)
        desktop.unlink()
        self.cli("export-launcher", self.id)
        self.assertEqual(desktop.read_text(), launcher)

        desktop_helper = "/usr/local/libexec/fba-desktop-helper"
        desktop_env = dict(os.environ, PKEXEC_UID=str(account.pw_uid))

        def desktop_action(*arguments, env=desktop_env):
            return subprocess.run([desktop_helper, *arguments], env=env,
                                  capture_output=True, text=True, timeout=15)

        def set_permission(key, value, *, authorized=True):
            environment = dict(os.environ, DOAS_USER="nobody")
            if not authorized:
                environment.pop("DOAS_USER")
            return subprocess.run(
                ["/usr/local/libexec/fba-permissions-helper", self.id, key, value],
                env=environment, capture_output=True, text=True, timeout=15)

        def set_save(value):
            result = set_permission("file-save", value)
            self.assertEqual(result.returncode, 0, result.stderr)

        def run_gui(enabled, number):
            token = secrets.token_hex(16)
            process = subprocess.Popen(["/usr/local/libexec/fba-run-helper", "--gui", token, self.id],
                                       env=dict(os.environ, DOAS_USER="nobody"),
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, umask=0o077)
            broker = None
            sockets = []
            session = state / ("session-" + token)
            try:
                with selectors.DefaultSelector() as selector:
                    selector.register(process.stdout, selectors.EVENT_READ)
                    self.assertTrue(selector.select(timeout=15), "helper policy timed out")
                policy = json.loads(process.stdout.readline().removeprefix(b"FBA_SESSION "))
                self.assertIs(policy["file_save"], enabled)
                self.assertFalse(policy["file_open"])
                session.mkdir(mode=0o700)
                os.chown(session, account.pw_uid, account.pw_gid)
                for name in (["wayland-1", "save-portal"] if enabled else ["wayland-1"]):
                    listener = socket.socket(socket.AF_UNIX)
                    listener.bind(str(session / name))
                    (session / name).chmod(0o600)
                    os.chown(session / name, account.pw_uid, account.pw_gid)
                    listener.listen(1)
                    listener.settimeout(10)
                    sockets.append(listener)
                if enabled:
                    destination = exports / f"export-{number}.txt"
                    broker = os.fork()
                    if broker == 0:
                        try:
                            os.initgroups(account.pw_name, account.pw_gid)
                            os.setgid(account.pw_gid)
                            os.setuid(account.pw_uid)
                            if pressure:
                                # Time out the partial upload quickly; keep production's byte cap.
                                portal.SAVE_SECONDS = 2
                            targets = [destination]
                            if pressure:
                                large = destination.with_suffix(".large")
                                targets = [destination, destination, large, destination]
                            for attempt, target in enumerate(targets):
                                if pressure and attempt == 2:
                                    baseline_rss = int(subprocess.check_output(
                                        ["/bin/ps", "-p", str(os.getpid()), "-o", "rss="], timeout=3))
                                    portal.SAVE_SECONDS = 15
                                connection, _ = sockets[-1].accept()
                                with connection:
                                    portal.handle_request(connection, True, lambda: {
                                        "destination": portal.selected_destination(target)})
                                if pressure and attempt < 2 and (
                                        target.exists() or any(exports.glob(".fba-save-*"))):
                                    os._exit(2)
                            if pressure:
                                peak_rss = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
                                growth = max(0, peak_rss - baseline_rss)
                                print(f"Save As broker peak RSS growth = {growth} KiB", flush=True)
                                if peak_rss == 0 or growth > 8192:
                                    os._exit(3)
                            os._exit(0)
                        except BaseException:
                            os._exit(1)
                (session / "ready").touch(mode=0o600)
                os.chown(session / "ready", account.pw_uid, account.pw_gid)
                output, error = process.communicate(timeout=20)
                self.assertEqual(process.returncode, 0, output.decode() + error.decode())
                self.assertIn(b"save=confirmed" if enabled else b"save=denied", error)
                self.assertIn(b"jailed=1 host-folder=hidden", error)
                if enabled:
                    if pressure:
                        self.assertEqual(destination.with_suffix(".large").stat().st_size, 64 * 1024 * 1024)
                    self.assertEqual(destination.read_bytes(), b"synthetic jail export\n")
                    self.assertEqual(destination.stat().st_uid, account.pw_uid)
                    self.assertEqual(destination.stat().st_mode & 0o777, 0o600)
                    pid, status = os.waitpid(broker, 0)
                    broker = None
                    self.assertEqual(status, 0)
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.communicate(timeout=15)
                if broker:
                    os.kill(broker, signal.SIGTERM)
                    os.waitpid(broker, 0)
                for listener in sockets:
                    listener.close()
                if session.exists():
                    shutil.rmtree(session)

        run_gui(True, 1)
        self.assertNotEqual(set_permission("file-save", "off", authorized=False).returncode, 0)
        undeclared = set_permission("network", "on")
        self.assertNotEqual(undeclared.returncode, 0)
        self.assertIn("does not grant", undeclared.stderr)
        bad_uid = dict(desktop_env, PKEXEC_UID="0")
        self.assertNotEqual(desktop_action("permission", self.id, "file-save", "off",
                                         env=bad_uid).returncode, 0)
        self.assertNotEqual(desktop_action("permission", self.id, "file-save", "off", "extra").returncode, 0)
        changed = desktop_action("permission", self.id, "file-save", "off")
        self.assertEqual(changed.returncode, 0, changed.stderr)
        run_gui(False, 2)
        self.assertIn("file-save\ton", self.cli("app-permissions", self.id).stdout)
        status = subprocess.run(
            ["/usr/bin/su", "-m", "nobody", "-c", f"/usr/local/bin/fba app-permissions {self.id}"],
            capture_output=True, text=True, timeout=15, check=True)
        self.assertIn("file-save\toff", status.stdout)

        self.manifest["version"] = "2"
        self.manifest["permissions"]["desktop"]["file-save"] = False
        self.cli("update", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        run_gui(False, 3)
        self.cli("rollback", self.id)
        run_gui(False, 4)
        set_save("on")
        run_gui(True, 5)
        removed = desktop_action("uninstall", self.id)
        self.assertEqual(removed.returncode, 0, removed.stderr)
        self.assertFalse(desktop.is_symlink())
        self.assertTrue(state.is_dir(), "desktop uninstall must preserve saved app data")
        after = [subprocess.check_output(command) for command in
                 (["mount", "-p"], ["jls", "-n"], ["ifconfig", "-l"], ["devfs", "rule", "showsets"],
                  ["sysctl", "-n", "net.inet.ip.forwarding"])]
        self.assertEqual(before, after)
        self.assertEqual(pf_before, Path("/dev/pf").exists())
        self.assertEqual(disk_pf, Path("/etc/pf.conf").read_bytes() if Path("/etc/pf.conf").exists() else None)

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM")
    def test_same_uid_host_process_is_not_visible_or_debuggable(self):
        account = pwd.getpwnam("nobody")
        pid = os.fork()
        if pid == 0:
            os.initgroups(account.pw_name, account.pw_gid)
            os.setgid(account.pw_gid)
            os.setuid(account.pw_uid)
            os.execl("/bin/sleep", "sleep", "120")
            os._exit(127)
        def stop_host_probe():
            for sig in (signal.SIGCONT, signal.SIGTERM):
                try: os.kill(pid, sig)
                except ProcessLookupError: pass
            os.waitpid(pid, 0)
        self.addCleanup(stop_host_probe)
        for _ in range(100):
            owner = subprocess.check_output(["ps", "-p", str(pid), "-o", "uid="], text=True).strip()
            if owner == str(account.pw_uid): break
            import time
            time.sleep(0.01)
        self.assertEqual(owner, str(account.pw_uid))
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        state = Path("/var/db/fba/data") / str(account.pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        probe = self.work / "host-process-probe"
        subprocess.run(["cc", "-static", "-DFBA_HOST_PID=" + str(pid), "-Wall", "-Wextra", "-Werror",
                        "-o", str(probe), str(ROOT / "tests/probe.c")], check=True)
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        self.assertIn("jailed=1", self.cli("run", "--user", "nobody", self.id).stdout)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED and Path("/dev/dsp0").exists(), "requires disposable VM with an OSS audio device")
    def test_audio_direction_and_device_ownership(self):
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        state = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        before = subprocess.check_output(["stat", "-f", "%u %g %Lp", "/dev/dsp0"])
        probe = self.work / "media-probe"
        subprocess.run(["cc", "-static", "-Wall", "-Wextra", "-Werror", "-o", str(probe), str(ROOT / "tests/media-probe.c")], check=True)
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        self.assertIn("audio=denied", self.cli("run", "--user", "nobody", self.id).stdout)
        self.manifest["version"] = "2"
        self.manifest["permissions"]["devices"] = ["audio-playback", "camera"]
        self.cli("update", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        self.assertIn("playback=ok microphone=denied chmod=denied mixer=hidden", self.cli("run", "--user", "nobody", self.id).stdout)
        self.assertEqual(before, subprocess.check_output(["stat", "-f", "%u %g %Lp", "/dev/dsp0"]))
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM")
    def test_backend_missing_or_interrupted_setup_fails_closed(self):
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        state = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        probe = self.work / "probe"
        subprocess.run(["cc", "-static", "-O2", "-o", str(probe), str(ROOT / "tests/probe.c")], check=True)
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        entry = Path("/usr/local/libexec/fba-appjail/bin/appjail")
        self.assertTrue(entry.is_symlink())
        original = os.readlink(entry)
        child_pid = self.work / "backend-child"
        metadata = Path("/var/db/fba/appjail/jails") / ("fba_" + self.id.removeprefix("org.r-freebsd."))
        before = [subprocess.check_output(command) for command in
                  (["mount", "-p"], ["jls", "-n"], ["ifconfig", "-l"], ["devfs", "rule", "showsets"])]
        try:
            entry.unlink()
            self.assertIn("backend is unavailable", self.cli("run", "--user", "nobody", self.id, success=False).stderr)
            self.assertFalse(metadata.exists())
            entry.write_text('#!/bin/sh\nif [ "$1" = start ]; then\n'
                             ' /bin/sleep 120 &\n echo $! > ' + shlex.quote(str(child_pid)) + '\n'
                             ' echo backend-fixture-ready >&2\n wait\nelse\n'
                             ' exec /usr/local/bin/appjail "$@"\nfi\n')
            entry.chmod(0o555)
            process = subprocess.Popen([str(FBA), "run", "--user", "nobody", self.id],
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            try:
                with selectors.DefaultSelector() as selector:
                    selector.register(process.stderr, selectors.EVENT_READ)
                    for _ in range(100):
                        self.assertTrue(selector.select(timeout=10))
                        line = process.stderr.readline()
                        self.assertTrue(line, "Backend exited before its interruption fixture")
                        if "backend-fixture-ready" in line: break
                    else: self.fail("Backend fixture did not start")
                process.send_signal(signal.SIGTERM)
                process.communicate(timeout=15)
                self.assertNotEqual(process.returncode, 0)
                with self.assertRaises(ProcessLookupError): os.kill(int(child_pid.read_text()), 0)
                self.assertFalse(metadata.exists())
                self.assertEqual(before, [subprocess.check_output(command) for command in
                                 (["mount", "-p"], ["jls", "-n"], ["ifconfig", "-l"], ["devfs", "rule", "showsets"])])
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=15)
        finally:
            entry.unlink(missing_ok=True)
            entry.symlink_to(original)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM")
    def test_backend_ignores_host_configuration_and_caller_overrides(self):
        config = Path("/usr/local/etc/appjail/appjail.conf")
        original = config.read_bytes() if config.exists() else None
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        account = pwd.getpwnam("nobody")
        state = Path("/var/db/fba/data") / str(account.pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        probe = self.work / "probe"
        subprocess.run(["cc", "-static", "-O2", "-o", str(probe), str(ROOT / "tests/probe.c")], check=True)
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        tripwire = b'echo "FBA loaded the unrelated host AppJail config" >&2\nexit 78\n'
        fake = self.work / "share/appjail/files"
        fake.mkdir(parents=True)
        (fake / "config.conf").write_bytes(tripwire)
        result = self.cli("run", "--user", "nobody", self.id,
                          env=dict(os.environ, APPJAIL_PREFIX=str(self.work), JAILDIR=str(self.work),
                                   USE_FIREWALL="pf", HOOKSDIR=str(self.work)))
        self.assertIn("jailed=1", result.stdout)
        self.assertEqual(config.read_bytes() if config.exists() else None, original)
        self.assertNotIn("unrelated host AppJail config", result.stderr)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM")
    def test_backend_refuses_stale_sessions_and_mounted_images(self):
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        self.cli("install", "--allow-unsigned", self.bundle())
        backend = Path("/var/db/fba/appjail/jails") / ("fba_" + self.id.removeprefix("org.r-freebsd."))
        backend.parent.mkdir(parents=True, exist_ok=True)
        self.assertFalse(backend.exists())
        backend.mkdir(mode=0o700)
        marker = backend / "do-not-delete"
        marker.write_text("existing backend session\n")
        self.assertIn("administrator recovery", self.cli("run", "--user", "nobody", self.id, success=False).stderr)
        self.cli("rollback", self.id, success=False)
        self.cli("uninstall", self.id, success=False)
        self.assertEqual(marker.read_text(), "existing backend session\n")
        marker.unlink(); backend.rmdir()
        mounted = self.work / "mounted-image"
        mounted.mkdir()
        revision = (appdir / "selection").read_text().splitlines()[0] if (appdir / "selection").exists() else "root"
        subprocess.run(["mount", "-t", "nullfs", str(appdir / revision), str(mounted)], check=True)
        try:
            self.assertIn("live mount", self.cli("uninstall", self.id, success=False).stderr)
        finally:
            subprocess.run(["umount", str(mounted)], check=True)
        self.cli("uninstall", self.id)

    def start_app(self, app_id, expected="jailed=1"):
        process = subprocess.Popen([str(FBA), "run", "--user", "nobody", app_id],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.addCleanup(lambda: process.kill() if process.poll() is None else None)
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            self.assertTrue(selector.select(timeout=30), "jailed app did not start")
            self.assertIn(expected, process.stdout.readline())
        return process

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM")
    def test_apps_run_together_stop_cleanly_and_recover_after_a_crash(self):
        # These two IDs differ only in the separator that jail names used to discard.
        ids = [self.id + ".two", self.id + "-two"]
        probe = self.work / "probe"
        subprocess.run(["cc", "-static", "-DFBA_TEST_GRACEFUL", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-o", str(probe), str(ROOT / "tests/probe.c")], check=True)
        data = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid)
        for app_id in ids:
            appdir = Path("/var/db/fba/apps") / app_id
            self.assertFalse(appdir.exists())
            self.assertFalse((data / app_id).exists())
            self.addCleanup(lambda path=data / app_id: shutil.rmtree(path) if path.exists() else None)
            self.addCleanup(self.clean_app, appdir)
            self.cli("install", "--allow-unsigned",
                     self.bundle(manifest=dict(self.manifest, id=app_id), probe=probe.read_bytes()))
        rulesets = lambda: set(subprocess.check_output(["devfs", "rule", "showsets"], text=True).split())
        snapshot = lambda: [subprocess.check_output(command) for command in
                            (["mount", "-p"], ["jls", "-n"], ["ifconfig", "-l"])]
        before, sets_before = snapshot(), rulesets()

        running = [self.start_app(app_id) for app_id in ids]
        self.assertIn("close it and try again",
                      self.cli("run", "--user", "nobody", ids[0], success=False).stderr)
        self.cli("uninstall", ids[1], success=False)
        for process, app_id in zip(running, ids):
            process.send_signal(signal.SIGTERM)
            stdout, stderr = process.communicate(timeout=30)
            self.assertEqual(process.returncode, 128 + signal.SIGTERM, stdout + stderr)
            self.assertEqual((data / app_id / "stopped").read_text(), "saved\n")
        self.assertEqual(before, snapshot())
        self.assertEqual(sets_before, rulesets())

        # Kill the launcher itself, as the kernel would when memory runs out.
        crashed = self.start_app(ids[0])
        crashed.kill()
        crashed.wait(timeout=10)  # The surviving app still holds the output pipes open.
        self.assertIn("still running without its launcher",
                      self.cli("run", "--user", "nobody", ids[0], success=False).stderr)
        jailname = "fba_" + ids[0].removeprefix("org.r-freebsd.").replace(".", "_")
        subprocess.run(["pkill", "-KILL", "-j", jailname, "."], check=True)
        for _ in range(50):
            if subprocess.run(["pgrep", "-j", jailname, "."], stdout=subprocess.DEVNULL).returncode: break
            time.sleep(0.1)
        crashed.stdout.close()
        crashed.stderr.close()
        result = self.cli("app-permissions", ids[0])
        self.cli("uninstall", ids[0])
        self.assertIn("Console", result.stdout)
        self.assertEqual(before, snapshot())
        self.assertFalse(Path("/var/db/fba/sessions", jailname).exists())
        # An unmounted ruleset is inert; only a crash leaves one until reboot.
        for ruleset in rulesets() - sets_before:
            subprocess.run(["devfs", "rule", "-s", ruleset, "delset"], check=True)
        journal = Path("/var/db/fba/sessions", "fba_" + ids[1].removeprefix("org.r-freebsd."))
        self.assertFalse(journal.exists())
        self.addCleanup(journal.unlink, missing_ok=True)
        phases = [("1", "App session ownership cannot be established")]
        if not Path("/dev/pf").exists():
            phases.append(("2", "Could not clean up an interrupted run"))
        for phase, message in phases:
            record = f"fba-session-2 {ids[1]} 0 {phase}\n"
            journal.write_text(record)
            self.assertIn(message, self.cli("uninstall", ids[1], success=False).stderr)
            self.assertEqual(journal.read_text(), record)
            self.assertEqual(before, snapshot())
        journal.unlink()
        self.cli("uninstall", ids[1])

    def test_relative_bundle_and_info(self):
        bundle = self.bundle()
        self.assertIn(self.id, self.cli("info", bundle.name, cwd=self.work).stdout)

    def test_invalid_manifest_fields(self):
        for field, value in [("id", "../../escape"), ("command", "/../escape"),
                             ("license_file", "../LICENSE"), ("name", "hidden\x00suffix"),
                             ("format_version", 2)]:
            with self.subTest(field=field):
                manifest = copy.deepcopy(self.manifest)
                manifest[field] = value
                self.cli("info", self.bundle(manifest=manifest), success=False)

    def test_unsupported_grants(self):
        for field, value in [("filesystem", ["home"]), ("devices", ["all"]),
                             ("network", "yes")]:
            with self.subTest(field=field):
                manifest = copy.deepcopy(self.manifest)
                manifest["permissions"][field] = value
                self.cli("info", self.bundle(manifest=manifest), success=False)

    def test_archive_boundaries(self):
        for name in ["../escape", "/tmp/escape", "a/../../escape", "a\\escape"]:
            with self.subTest(path=name):
                entry = tarfile.TarInfo(name)
                entry.size = 1
                self.cli("info", self.bundle(entries=[(entry, b"x")]), success=False)
        for kind in [tarfile.CHRTYPE, tarfile.FIFOTYPE, tarfile.LNKTYPE]:
            with self.subTest(kind=kind):
                entry = tarfile.TarInfo("special")
                entry.type, entry.linkname = kind, "LICENSE"
                self.cli("info", self.bundle(entries=[(entry, b"")]), success=False)

    def test_duplicate_and_symlink_ancestor(self):
        duplicate = tarfile.TarInfo("./LICENSE")
        self.cli("info", self.bundle(entries=[(duplicate, b"")]), success=False)
        link = tarfile.TarInfo("app")
        link.type, link.linkname = tarfile.SYMTYPE, "/tmp"
        self.cli("info", self.bundle(entries=[(link, b"")]), success=False)

    def test_regular_input_only(self):
        fifo = self.work / "fifo"
        os.mkfifo(fifo)
        self.cli("info", fifo, success=False)
        link = self.work / "link"
        link.symlink_to(self.bundle())
        self.cli("info", link, success=False)
        self.cli("info", self.work, success=False)
        empty = self.work / "empty"
        empty.touch()
        self.cli("info", empty, success=False)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_SDK") == "1",
                         "requires installed SDK and ordinary-user compiler execution")
    def test_sdk_compiles_c_and_keeps_previous_output_when_compilation_fails(self):
        user = pwd.getpwnam("nobody")
        self.work.chmod(0o755)
        os.chown(self.work, user.pw_uid, user.pw_gid)
        source = self.work / "hello.c"
        source.write_text('int main(void) { return 0; }\n')
        (self.work / "LICENSE").write_text("Synthetic SDK test fixture\n")
        recipe = self.work / "fba.json"
        recipe.write_text(json.dumps({"app": {key: value for key, value in self.manifest.items()
                                              if key not in ("format", "format_version", "runtime")},
                                     "build": {"command": ["cc", "hello.c", "-o", "hello"],
                                               "binary": "hello", "resources": [
                                                   {"source": "LICENSE", "target": "LICENSE"}]}}))
        command = "/usr/local/bin/fba build " + shlex.quote(str(recipe))
        result = subprocess.run(["su", "-m", "nobody", "-c", command], capture_output=True,
                                text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        output = self.work / "dist" / (self.id + ".fba")
        original = hashlib.sha256(output.read_bytes()).hexdigest()
        self.assertIn(self.id, self.cli("info", output).stdout)
        with tarfile.open(output) as archive:
            self.assertIn("libexec/ld-elf.so.1", archive.getnames())
            self.assertIn("runtime-packages.json", archive.getnames())
            self.assertTrue(archive.extractfile("app/probe").read().startswith(b"\x7fELF"))
        source.write_text("#error intentional compilation failure\n")
        result = subprocess.run(["su", "-m", "nobody", "-c", command], capture_output=True,
                                text=True, timeout=30)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(original, hashlib.sha256(output.read_bytes()).hexdigest())
        self.cli("build", recipe, success=False)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_AUTH_HELPER") == "1",
                         "requires installed helper and disposable-VM doas test policy")
    def test_native_authorization_helper(self):
        self.assertEqual(os.geteuid(), 0)
        config = Path("/usr/local/etc/doas.conf")
        self.assertFalse(config.exists(), "refusing to replace an existing doas policy")
        probe = self.work / "probe"
        subprocess.run(["cc", "-static", "-O2", "-o", str(probe), str(ROOT / "tests/probe.c")],
                       check=True)
        appdir = Path("/var/db/fba/apps") / self.id
        state = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid) / self.id
        self.assertFalse(appdir.exists())
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        self.addCleanup(self.clean_app, appdir)
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        config.write_text("permit nopass nobody as root cmd /usr/local/libexec/fba-run-helper\n")
        config.chmod(0o600)
        self.addCleanup(lambda: config.unlink(missing_ok=True))
        command = "/usr/local/bin/fba run " + self.id
        result = subprocess.run(["su", "-m", "nobody", "-c", command], capture_output=True,
                                text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("uid=65534 jailed=1", result.stdout)
        result = subprocess.run(["su", "-m", "nobody", "-c",
                                 "DOAS_USER=root " + command], capture_output=True,
                                text=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("uid=65534 jailed=1", result.stdout)
        result = subprocess.run(["su", "-m", "nobody", "-c",
                                 "/usr/local/bin/doas /usr/local/libexec/fba-run-helper uninstall " + self.id],
                                capture_output=True, text=True, timeout=15)
        self.assertNotEqual(result.returncode, 0)
        result = subprocess.run(["/usr/local/libexec/fba-run-helper", self.id],
                                capture_output=True, text=True, timeout=15,
                                env={"PATH": "/usr/bin:/bin"})
        self.assertNotEqual(result.returncode, 0)
        config.unlink()
        result = subprocess.run(["su", "-m", "nobody", "-c", command], capture_output=True,
                                text=True, timeout=15)
        self.assertNotEqual(result.returncode, 0)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED, "requires disposable VM and root-managed test key")
    def test_signatures_and_publisher_pinning(self):
        self.assertEqual(os.geteuid(), 0)
        keys = Path("/usr/local/etc/fba/keys")
        keys.mkdir(parents=True, exist_ok=True, mode=0o755)
        publisher = f"fba-test-{os.getpid()}"
        public = keys / (publisher + ".pem")
        other = keys / (publisher + "-other.pem")
        self.assertFalse(public.exists())
        self.assertFalse(other.exists())
        self.addCleanup(lambda: public.unlink(missing_ok=True))
        self.addCleanup(lambda: other.unlink(missing_ok=True))
        private = self.work / "private.pem"
        subprocess.run(["openssl", "genpkey", "-algorithm", "Ed25519", "-out", str(private)],
                       check=True, capture_output=True)
        subprocess.run(["openssl", "pkey", "-in", str(private), "-pubout", "-out", str(public)],
                       check=True, capture_output=True)
        shutil.copyfile(public, other)
        bundle = self.bundle()
        signature = self.work / "app.sig"

        def sign():
            subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", str(private),
                            "-rawin", "-in", str(bundle), "-out", str(signature)],
                           check=True, capture_output=True)

        def signed(command, key=publisher, **kwargs):
            return self.cli(command, "--key", key, "--signature", signature, bundle, **kwargs)

        sign()
        signed("verify")
        signed("verify", key="../escape", success=False)
        signed("verify", key="missing-publisher", success=False)
        signature.write_bytes(b"bad")
        signed("verify", success=False)
        signature.write_bytes(bytes(64))
        signed("verify", success=False)
        sign()
        public.chmod(0o666)
        signed("verify", success=False)
        public.chmod(0o644)
        sign()
        with bundle.open("ab") as output:
            output.write(b"tampered")
        signed("verify", success=False)
        bundle = self.bundle()
        sign()
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        self.cli("install", bundle, success=False)
        signed("install")
        self.manifest["version"] = "2"
        bundle = self.bundle()
        sign()
        self.cli("update", "--allow-unsigned", bundle, success=False)
        signed("update", key=publisher + "-other", success=False)
        signed("update")
        self.cli("rollback", self.id)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_NETWORK_STOCK") == "1",
                         "requires a stock disposable FreeBSD VM with Internet access")
    def test_stock_internet_and_permission_toggle(self):
        snapshots = [["/sbin/ifconfig", "-l"], ["sysctl", "-n", "net.inet.ip.forwarding"]]
        before = [subprocess.check_output(command) for command in snapshots]
        pfdev = Path("/dev/pf")
        self.assertFalse(pfdev.exists(), "stock test requires an unloaded PF module")
        pfconf = Path("/etc/pf.conf")
        config = pfconf.read_bytes() if pfconf.exists() else None
        self.addCleanup(self.clean_app, Path("/var/db/fba/apps") / self.id)
        state = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid) / self.id
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)

        import socket
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
            route.connect(("1.1.1.1", 443))
            host = route.getsockname()[0]
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.addCleanup(listener.close)
        listener.bind((host, 0))
        listener.listen()
        port = listener.getsockname()[1]
        with socket.create_connection((host, port), timeout=2):
            listener.accept()[0].close()

        probe = self.work / "network-probe"
        subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DFBA_TEST_TOGGLE_NETWORK", f'-DTEST_HOST="{host}"', f"-DTEST_HOST_PORT={port}",
                        "-o", str(probe),
                        str(ROOT / "tests/network-probe.c")], check=True)
        self.manifest["permissions"]["network"] = True
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))

        def run_app():
            return self.cli("run", "--user", "nobody", self.id).stdout

        self.assertIn("dns=ok public-tcp=ok host-private-metadata=denied ipv6=denied", run_app())
        desktop_env = dict(os.environ, PKEXEC_UID=str(pwd.getpwnam("nobody").pw_uid))
        for value, evidence in (("off", "public-tcp=denied by app permission"), ("on", "dns=ok public-tcp=ok")):
            subprocess.run(["/usr/local/libexec/fba-desktop-helper", "permission", self.id, "network", value],
                           env=desktop_env, check=True, capture_output=True, timeout=15)
            self.assertIn(evidence, run_app())
        # An unexpected broker exit must stop the app and release the jail.
        subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DFBA_TEST_SLEEP", "-o", str(probe),
                        str(ROOT / "tests/network-probe.c")], check=True)
        self.manifest["version"] = "2"
        self.cli("update", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        process = subprocess.Popen([str(FBA), "run", "--user", "nobody", self.id],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)
                self.assertTrue(selector.select(timeout=15))
                self.assertIn("dns=ok", process.stdout.readline())
            ps = subprocess.check_output(["ps", "-ax", "-o", "pid=", "-o", "ppid=", "-o", "jid="], text=True)
            brokers = [int(child) for child, parent, jid in map(str.split, ps.splitlines())
                       if int(parent) == process.pid and int(jid) == 0]
            self.assertEqual(len(brokers), 1, ps)
            os.kill(brokers[0], signal.SIGKILL)
            output, error = process.communicate(timeout=20)
            self.assertEqual(process.returncode, os.EX_UNAVAILABLE, output + error)
            self.assertIn("The app's Internet service closed unexpectedly", error)
            cleaned = subprocess.run(["jls", "-j", "fba_" + self.id.removeprefix("org.r-freebsd.")],
                                     capture_output=True, timeout=5)
            self.assertNotEqual(cleaned.returncode, 0)
        finally:
            if process.poll() is None:
                process.terminate()
                process.communicate(timeout=20)

        self.assertFalse(pfdev.exists(), "FBA loaded PF on a stock host")
        self.assertEqual(before, [subprocess.check_output(command) for command in snapshots])
        self.assertEqual(config, pfconf.read_bytes() if pfconf.exists() else None)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_NETWORK") == "1",
                         "requires administrator-provisioned disposable PF fixture")
    def test_internet_permissions_preserve_host_firewall(self):
        snapshots = [["/sbin/pfctl", "-sr"], ["/sbin/pfctl", "-sn"],
                     ["/sbin/pfctl", "-t", "fba_test_canary", "-Ts"],
                     ["/sbin/ifconfig", "-l"], ["sysctl", "-n", "net.inet.ip.forwarding"]]
        before = [subprocess.check_output(command) for command in snapshots]
        pfconf = Path("/etc/pf.conf")
        config = pfconf.read_bytes() if pfconf.exists() else None
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists())
        self.addCleanup(self.clean_app, appdir)
        state = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(self.clean_state, state)
        probe = self.work / "network-probe"
        for sleeping in (False, True):
            subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                            *(["-DFBA_TEST_SLEEP"] if sleeping else []),
                            "-o", str(probe), str(ROOT / "tests/network-probe.c")], check=True)
            self.manifest["permissions"]["network"] = True
            self.manifest["version"] = "2" if sleeping else "1"
            bundle = self.bundle(probe=probe.read_bytes())
            self.cli("update" if sleeping else "install", "--allow-unsigned", bundle)
            if not sleeping:
                anchor = "fba/fba_" + self.id.removeprefix("org.r-freebsd.")
                fixture = self.work / "occupied-anchor.conf"
                fixture.write_text('block in on lo0 from 192.0.2.99 to 192.0.2.100 label "occupied-anchor"\n')
                subprocess.run(["pfctl", "-a", anchor, "-f", str(fixture)], check=True)
                occupied = subprocess.check_output(["pfctl", "-a", anchor, "-sr"])
                try:
                    self.assertIn("already occupied", self.cli("run", "--user", "nobody", self.id, success=False).stderr)
                    self.assertEqual(occupied, subprocess.check_output(["pfctl", "-a", anchor, "-sr"]))
                finally:
                    subprocess.run(["pfctl", "-a", anchor, "-F", "rules"], check=True)
                fixture.write_text('table <occupied_table> persist { 192.0.2.99 }\n')
                subprocess.run(["pfctl", "-a", anchor, "-f", str(fixture)], check=True)
                occupied = subprocess.check_output(["pfctl", "-a", anchor, "-t", "occupied_table", "-Ts"])
                try:
                    self.assertIn("already occupied", self.cli("run", "--user", "nobody", self.id, success=False).stderr)
                    self.assertEqual(occupied, subprocess.check_output(["pfctl", "-a", anchor, "-t", "occupied_table", "-Ts"]))
                finally:
                    subprocess.run(["pfctl", "-a", anchor, "-F", "Tables"], check=True)
                self.assertIn("dns=ok public-tcp=ok host-private-metadata=denied ipv6=denied",
                              self.cli("run", "--user", "nobody", self.id).stdout)
            else:
                process = subprocess.Popen([str(FBA), "run", "--user", "nobody", self.id],
                                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                self.addCleanup(lambda: process.kill() if process.poll() is None else None)
                with selectors.DefaultSelector() as selector:
                    selector.register(process.stdout, selectors.EVENT_READ)
                    self.assertTrue(selector.select(timeout=14))
                    self.assertIn("dns=ok", process.stdout.readline())
                process.send_signal(signal.SIGTERM)
                stdout, stderr = process.communicate(timeout=20)
                self.assertEqual(process.returncode, 143, stdout + stderr)
            self.assertEqual(before, [subprocess.check_output(command) for command in snapshots])
            self.assertEqual(config, pfconf.read_bytes() if pfconf.exists() else None)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_NETWORK") == "1",
                         "requires administrator-provisioned disposable PF fixture")
    def test_online_apps_run_together_and_recover_independently(self):
        ids = [self.id + ".one", self.id + ".two"]
        probe = self.work / "network-probe"
        subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror", "-DFBA_TEST_SLEEP",
                        "-o", str(probe), str(ROOT / "tests/network-probe.c")], check=True)
        self.manifest["permissions"]["network"] = True
        data = Path("/var/db/fba/data") / str(pwd.getpwnam("nobody").pw_uid)
        for app_id in ids:
            appdir = Path("/var/db/fba/apps") / app_id
            self.assertFalse(appdir.exists())
            self.assertFalse((data / app_id).exists())
            self.addCleanup(self.clean_state, data / app_id)
            self.addCleanup(self.clean_app, appdir)
            self.cli("install", "--allow-unsigned",
                     self.bundle(manifest=dict(self.manifest, id=app_id), probe=probe.read_bytes()))
        jails = ["fba_" + app_id.removeprefix("org.r-freebsd.").replace(".", "_") for app_id in ids]
        snapshot = lambda: [subprocess.check_output(command) for command in
                            (["pfctl", "-sr"], ["pfctl", "-sn"], ["ifconfig", "-l"], ["jls", "-n"])]
        rulesets = lambda: set(subprocess.check_output(["devfs", "rule", "showsets"], text=True).split())
        before, sets_before = snapshot(), rulesets()

        def stop(process):
            process.send_signal(signal.SIGTERM)
            stdout, stderr = process.communicate(timeout=30)
            self.assertEqual(process.returncode, 128 + signal.SIGTERM, stdout + stderr)

        for process in [self.start_app(app_id, "dns=ok public-tcp=ok") for app_id in ids]:
            stop(process)
        self.assertEqual(before, snapshot())

        # A crashed app keeps its address; another app must still get online.
        crashed = self.start_app(ids[0], "dns=ok public-tcp=ok")
        crashed.kill()
        crashed.wait(timeout=10)
        other = self.start_app(ids[1], "dns=ok public-tcp=ok")
        subprocess.run(["pkill", "-KILL", "-j", jails[0], "."], check=True)
        time.sleep(1)
        crashed.stdout.close()
        crashed.stderr.close()
        # Interrupted cleanup: the interface is already gone, but its rules remain.
        for name in subprocess.check_output(["ifconfig", "-l"], text=True).split():
            if name.startswith("epair") and "description: fba:" + jails[0] + "\n" in subprocess.check_output(["ifconfig", name], text=True):
                subprocess.run(["ifconfig", name, "destroy"], check=True)
        self.assertTrue(subprocess.check_output(["pfctl", "-a", "fba/" + jails[0], "-sr"]))
        stop(self.start_app(ids[0], "dns=ok public-tcp=ok"))
        self.assertIsNone(other.poll(), "recovering one app disturbed another")
        stop(other)
        self.assertEqual(before, snapshot())
        for ruleset in rulesets() - sets_before:
            subprocess.run(["devfs", "rule", "-s", ruleset, "delset"], check=True)
        for app_id in ids:
            self.cli("uninstall", app_id)

    @unittest.skipUnless(PRIVILEGED and os.environ.get("FBA_TEST_FIREWALL_POLICY") == "1",
                         "requires explicitly provisioned, disposable policy-reload fixture")
    def test_host_firewall_decisions_are_authoritative(self):
        baseline = ('block drop all\nanchor "fba/*" all\n'
                    'pass all flags S/SA keep state (if-bound) label "fba-policy-test-only"\n')
        original = subprocess.check_output(["pfctl", "-sr"], text=True)
        self.assertEqual(original, baseline, "refusing to reload a non-test host firewall")
        self.assertEqual(subprocess.check_output(["pfctl", "-sn"], text=True), 'nat-anchor "fba/*" all\n')
        remote = os.environ.get("SSH_CONNECTION", "").split()
        self.assertEqual(len(remote), 4, "run this disposable test through its tracked SSH connection")
        endpoint = remote[0] + ":" + remote[1]
        import re
        def ssh_states():
            # Each state header is followed by its detail lines.
            ids, selected = [], False
            for line in subprocess.check_output(["pfctl", "-ss", "-vv"], text=True).splitlines():
                if line and not line[0].isspace(): selected = endpoint in line
                match = re.search(r"id: ([0-9a-f]+)", line)
                if selected and match: ids.append(match.group(1))
            return ids
        unrelated = ssh_states()
        self.assertTrue(unrelated)
        snapshots = [["pfctl", "-t", "fba_test_canary", "-Ts"], ["ifconfig", "-l"],
                     ["sysctl", "-n", "net.inet.ip.forwarding"], ["devfs", "rule", "showsets"]]
        before = [subprocess.check_output(command) for command in snapshots]
        pfconf = Path("/etc/pf.conf")
        disk_policy = pfconf.read_bytes() if pfconf.exists() else None
        import ipaddress
        address = next(line.split()[1] for line in Path("/etc/resolv.conf").read_text().splitlines()
                       if line.strip().startswith("nameserver ")
                       and isinstance(ipaddress.ip_address(line.split()[1]), ipaddress.IPv4Address)
                       and not ipaddress.ip_address(line.split()[1]).is_loopback)
        probe = self.work / "policy-probe"
        subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                        '-DTEST_DNS="' + address + '"', "-o", str(probe), str(ROOT / "tests/policy-probe.c")], check=True)
        appdir = Path("/var/db/fba/apps") / self.id
        state = Path("/var/db/fba/data/65534") / self.id
        self.assertFalse(appdir.exists()); self.assertFalse(state.exists())
        self.addCleanup(self.clean_state, state)
        self.addCleanup(self.clean_app, appdir)
        self.manifest["permissions"]["network"] = True
        self.cli("install", "--allow-unsigned", self.bundle(probe=probe.read_bytes()))
        policy = self.work / "host-policy.conf"
        prefix = 'nat-anchor "fba/*"\ntable <fba_test_canary> persist { 192.0.2.123 }\n'
        base_filter = 'block all\nanchor "fba/*"\n'
        allow = 'pass all keep state (if-bound) label "fba-policy-test-only"\n'
        def load(extra="", passes=allow, hook=base_filter):
            policy.write_text(prefix + hook + extra + passes)
            subprocess.run(["pfctl", "-f", str(policy)], check=True, capture_output=True)
        def host_rules():
            rules = subprocess.check_output(["pfctl", "-a", "*", "-sr"], text=True)
            return re.sub(r'anchor "fba/\*" all \{\n.*?^\}', 'anchor "fba/*" all {\n}',
                          rules, flags=re.MULTILINE | re.DOTALL)
        cases = [
            ("allowed TCP and UDP replies", "", allow, "tcp=1 dns-udp=1", "tcp=1 dns-udp=1"),
            ("host egress TCP deny", 'block return out quick inet proto tcp to 1.1.1.1 port 443\n', allow, "tcp=0 dns-udp=1", "tcp=0 dns-udp=1"),
            ("nested host egress deny", 'anchor "host-deny" {\nblock return out quick inet proto tcp to 1.1.1.1 port 443\n}\n', allow, "tcp=0 dns-udp=1", "tcp=0 dns-udp=1"),
            ("host egress DNS deny", 'block return out quick inet proto udp to ' + address + ' port 53\n', allow, "tcp=1 dns-udp=0", "tcp=1 dns-udp=0"),
            ("host ingress deny after FBA hook", 'block return in quick inet proto tcp from 10.253.0.2 to 1.1.1.1 port 443\n', allow, "tcp=1 dns-udp=1", "tcp=0 dns-udp=1"),
            ("host default deny", "", "", "tcp=0 dns-udp=0", "tcp=0 dns-udp=0"),
        ]
        try:
            for name, extra, passes, host_expected, app_expected in cases:
                with self.subTest(policy=name):
                    load(extra, passes)
                    before_rules = host_rules()
                    host = subprocess.run([str(probe)], capture_output=True, text=True, timeout=8)
                    self.assertEqual(host.stdout.strip(), host_expected)
                    self.assertEqual(self.cli("run", "--user", "nobody", self.id).stdout.strip(), app_expected)
                    self.assertEqual(host_rules(), before_rules)
                    self.assertNotIn("10.253.0.2", subprocess.check_output(["pfctl", "-ss"], text=True))
                    for selector in ("-sr", "-sn", "-sTables"):
                        anchor = "fba/fba_" + self.id.removeprefix("org.r-freebsd.")
                        self.assertEqual(subprocess.check_output(["pfctl", "-a", anchor, selector]), b"")
                    self.assertEqual(unrelated, ssh_states())
            for name, passes, hook in [
                ("floating states", 'pass all keep state label "fba-policy-test-only"\n', base_filter),
                ("legacy quick hook", allow, 'block all\nanchor "fba/*" quick\n'),
                ("nested floating states", 'anchor "host-floating" {\npass all keep state\n}\n', base_filter),
            ]:
                with self.subTest(refused=name):
                    load(passes=passes, hook=hook)
                    rules = subprocess.check_output(["pfctl", "-a", "*", "-sr"])
                    self.cli("run", "--user", "nobody", self.id, success=False)
                    self.assertEqual(subprocess.check_output(["pfctl", "-a", "*", "-sr"]), rules)
                    self.assertEqual(unrelated, ssh_states())
            with self.subTest(preserved="existing state for an app address"):
                import socket
                load()
                subprocess.run(["ifconfig", "lo0", "inet", "10.253.0.2/32", "alias"], check=True)
                canary = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                try:
                    canary.bind(("10.253.0.2", 0))
                    canary.sendto(b"fba-policy-state-canary", ("1.1.1.1", 9))
                finally:
                    canary.close()
                    subprocess.run(["ifconfig", "lo0", "inet", "10.253.0.2", "-alias"], check=True)
                try:
                    def reserved_states():
                        return sorted(line for line in subprocess.check_output(["pfctl", "-ss"]).splitlines()
                                      if b"10.253.0.2:" in line)
                    states = reserved_states()
                    self.assertTrue(states)
                    # The app takes the next free address and never touches these states.
                    result = self.cli("run", "--user", "nobody", self.id)
                    self.assertEqual(result.stdout.strip(), "tcp=1 dns-udp=1")
                    self.assertEqual(reserved_states(), states)
                    self.assertEqual(unrelated, ssh_states())
                finally:
                    subprocess.run(["pfctl", "-k", "10.253.0.2"], check=True, capture_output=True)
            with self.subTest(refused="PF skip on the owned interface"):
                pair = subprocess.check_output(["ifconfig", "epair", "create"], text=True).strip()
                subprocess.run(["ifconfig", pair, "destroy"], check=True)
                policy.write_text("set skip on " + pair + "\n" + prefix + base_filter + allow)
                subprocess.run(["pfctl", "-f", str(policy)], check=True, capture_output=True)
                self.assertIn("must not be skipped", self.cli("run", "--user", "nobody", self.id, success=False).stderr)
                self.assertEqual(unrelated, ssh_states())
        finally:
            load()
        self.assertEqual(subprocess.check_output(["pfctl", "-sr"], text=True), baseline)
        self.assertEqual(before, [subprocess.check_output(command) for command in snapshots])
        self.assertEqual(disk_policy, pfconf.read_bytes() if pfconf.exists() else None)
        self.cli("uninstall", self.id)

    @unittest.skipUnless(PRIVILEGED, "requires disposable FreeBSD VM and FBA_TEST_PRIVILEGED=1")
    def test_lifecycle_and_isolation(self):
        self.assertEqual(platform.system(), "FreeBSD")
        self.assertEqual(os.geteuid(), 0)
        appdir = Path("/var/db/fba/apps") / self.id
        self.assertFalse(appdir.exists(), "refusing to overwrite an existing app")
        probe = self.work / "probe"
        subprocess.run(["cc", "-static", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-o", str(probe), str(ROOT / "tests/probe.c")], check=True)
        account = "nobody"
        state = Path("/var/db/fba/data") / str(pwd.getpwnam(account).pw_uid) / self.id
        self.assertFalse(state.exists())
        self.addCleanup(lambda: shutil.rmtree(state) if state.exists() else None)
        host_file = Path("/etc/fba-host-only")
        self.assertFalse(host_file.exists())
        host_file.write_text("host-only sentinel\n")
        self.addCleanup(host_file.unlink)
        self.addCleanup(self.clean_app, appdir)
        forwarding = subprocess.check_output(["sysctl", "-n", "net.inet.ip.forwarding"])
        mounts = subprocess.check_output(["mount", "-p"])
        jails = subprocess.check_output(["jls", "-n"])
        interfaces = subprocess.check_output(["ifconfig", "-l"])
        devfs_sets = subprocess.check_output(["devfs", "rule", "showsets"])
        bundle = self.bundle(probe=probe.read_bytes())
        self.cli("install", "--allow-unsigned", bundle)
        self.cli("install", "--allow-unsigned", bundle, success=False)
        self.assertIn(self.id, self.cli("list").stdout)
        self.cli("rollback", self.id, success=False)
        run = self.cli("run", "--user", account, self.id)
        self.assertIn("jailed=1", run.stdout)
        self.assertIn("state=1", run.stdout)
        self.assertIn("gpu=none", run.stdout)
        self.cli("run", "--user", "root", self.id, success=False)
        self.cli("run", "--user", "fba-no-such-account", self.id, success=False)
        self.cli("update", "--allow-unsigned", bundle, success=False)
        self.manifest["version"] = "2"
        self.manifest["permissions"]["devices"] = ["gpu"]
        updated = self.bundle(name="v2.fba", probe=probe.read_bytes())
        self.cli("update", "--allow-unsigned", updated)
        row = next(line.split() for line in self.cli("list").stdout.splitlines() if line.split()[0] == self.id)
        self.assertEqual(row[1], "2")
        gpu_run = self.cli("run", "--user", account, self.id)
        self.assertIn("state=2", gpu_run.stdout)
        if not Path("/dev/dri").exists():
            self.assertIn("gpu=unavailable", gpu_run.stdout)
        self.cli("rollback", self.id)
        row = next(line.split() for line in self.cli("list").stdout.splitlines() if line.split()[0] == self.id)
        self.assertEqual(row[1], "1")
        self.cli("rollback", self.id)
        self.cli("run", "--user", account, self.id)
        corrupt = self.work / "bad.fba"
        corrupt.write_bytes(b"not an archive")
        self.cli("update", "--allow-unsigned", corrupt, success=False)
        self.cli("run", "--user", account, self.id)
        self.manifest["version"] = "3"
        self.manifest["permissions"]["network"] = True
        self.cli("update", "--allow-unsigned", self.bundle(name="network.fba", probe=probe.read_bytes()))
        self.assertEqual(forwarding, subprocess.check_output(
            ["sysctl", "-n", "net.inet.ip.forwarding"]))
        self.cli("rollback", self.id)
        sleeper = self.work / "sleeper"
        subprocess.run(["cc", "-static", "-DFBA_TEST_SLEEP", "-O2", "-Wall", "-Wextra",
                        "-Werror", "-o", str(sleeper), str(ROOT / "tests/probe.c")], check=True)
        self.manifest["version"] = "4"
        self.manifest["permissions"]["network"] = False
        self.cli("update", "--allow-unsigned", self.bundle(name="sleeper.fba", probe=sleeper.read_bytes()))
        process = subprocess.Popen([str(FBA), "run", "--user", account, self.id],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.addCleanup(lambda: process.kill() if process.poll() is None else None)
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            self.assertTrue(selector.select(timeout=10), "jailed app did not start")
            self.assertIn("jailed=1", process.stdout.readline())
        new_device = subprocess.check_output(["mdconfig", "-a", "-t", "malloc", "-s", "1m"], text=True).strip()
        try:
            self.assertTrue(Path("/dev", new_device).exists())
            # Resolve the installed selection record through the live jail's actual image path.
            live_root = subprocess.check_output(["jls", "-j", "fba_" + self.id.removeprefix("org.r-freebsd."), "path"], text=True).strip()
            self.assertFalse((Path(live_root) / "dev" / new_device).exists(), "hot-plugged disk leaked into app devfs")
        finally:
            subprocess.run(["mdconfig", "-d", "-u", new_device.removeprefix("md")], check=True)
        self.cli("uninstall", self.id, success=False)
        self.cli("update", "--allow-unsigned", updated, success=False)
        self.cli("rollback", self.id, success=False)
        process.send_signal(signal.SIGTERM)
        stdout, stderr = process.communicate(timeout=20)
        self.assertEqual(process.returncode, 128 + signal.SIGTERM, stdout + stderr)
        self.cli("rollback", self.id)
        self.cli("run", "--user", account, self.id)
        self.work.chmod(0o755)
        public_fba = self.work / "fba"
        shutil.copyfile(FBA, public_fba)
        public_fba.chmod(0o755)
        result = subprocess.run(["su", "-m", account, "-c", shlex.quote(str(public_fba)) + " list"],
                                capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(self.id, result.stdout)
        result = subprocess.run(["su", "-m", account, "-c",
                                 shlex.quote(str(public_fba)) + " uninstall " + self.id],
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.cli("uninstall", self.id)
        self.assertFalse(appdir.exists())
        self.assertTrue((state / "counter").exists(), "uninstall must preserve user data")
        self.assertEqual(mounts, subprocess.check_output(["mount", "-p"]))
        self.assertEqual(devfs_sets, subprocess.check_output(["devfs", "rule", "showsets"]))
        self.assertEqual(jails, subprocess.check_output(["jls", "-n"]))
        self.assertEqual(interfaces, subprocess.check_output(["ifconfig", "-l"]))
        self.cli("uninstall", self.id, success=False)


if __name__ == "__main__":
    unittest.main(verbosity=2)
