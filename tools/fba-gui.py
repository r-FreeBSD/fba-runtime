#!/usr/bin/env python3
"""Launch an installed GUI bundle using a private, authenticated nested X display."""
import os
from pathlib import Path
import re
import secrets
import shutil
import signal
import subprocess
import sys
import tempfile
import time

PREFIX = Path(__file__).resolve().parent.parent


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


def ready(process, condition, message, seconds=15):
    deadline = time.monotonic() + seconds
    while not condition():
        if process.poll() is not None:
            raise RuntimeError(message)
        if time.monotonic() >= deadline:
            raise RuntimeError(message + " (timed out)")
        time.sleep(0.05)


def launch(app_id):
    if os.geteuid() == 0:
        raise ValueError("Launch the UI as your ordinary desktop account")
    if not re.fullmatch(r"org\.r-freebsd\.[A-Za-z0-9][A-Za-z0-9.-]*", app_id):
        raise ValueError("Invalid app ID")
    if not os.environ.get("DISPLAY"):
        raise ValueError("An active X11 desktop is required for the nested display")
    for command in ("Xephyr", "socat", "xauth", "doas"):
        if not (PREFIX / "bin" / command).is_file():
            raise ValueError(f"Required host tool is unavailable: {command}")
    xephyr = proxy = helper = None
    session = None
    token = secrets.token_hex(16)
    state = Path("/var/db/fba/data") / str(os.getuid()) / app_id
    try:
        with tempfile.TemporaryDirectory(prefix="fba-display-") as temp:
            work = Path(temp)
            authority = work / "authority"
            authority.touch(mode=0o600)
            subprocess.run([str(PREFIX / "bin/xauth"), "-f", str(authority)],
                           input=f"add :0 . {secrets.token_hex(16)}\n", text=True,
                           check=True, stdout=subprocess.DEVNULL)
            entries = subprocess.check_output([str(PREFIX / "bin/xauth"), "-f", str(authority), "nlist"], text=True)
            wildcard = "\n".join("ffff" + entry[4:] for entry in entries.splitlines()) + "\n"
            subprocess.run([str(PREFIX / "bin/xauth"), "-f", str(authority), "nmerge", "-"],
                           input=wildcard, text=True, check=True)
            with (work / "display").open("w+b") as display:
                xephyr = subprocess.Popen([str(PREFIX / "bin/Xephyr"), "-displayfd", str(display.fileno()),
                    "-auth", str(authority), "-nolisten", "tcp", "-noreset", "-screen", "960x640",
                    "-extension", "MIT-SHM", "-title", "FBA — " + app_id],
                    pass_fds=(display.fileno(),), start_new_session=True)
                ready(xephyr, lambda: os.fstat(display.fileno()).st_size > 0,
                      "The nested X server could not start")
                display.seek(0)
                number = display.read(32).strip()
                if not number.isdigit() or int(number) > 65535:
                    raise ValueError("Invalid nested display number")
            helper = subprocess.Popen([str(PREFIX / "bin/doas"), str(PREFIX / "libexec/fba-run-helper"),
                                       "--gui", token, app_id])
            # Authentication can take time; the root helper creates state only after authorization.
            ready(helper, state.is_dir, "Authorization failed or app state is unavailable", seconds=300)
            session = state / ("x11-" + token)
            session.mkdir(mode=0o700)
            shutil.copyfile(authority, session / "authority")
            (session / "authority").chmod(0o600)
            proxy = subprocess.Popen([str(PREFIX / "bin/socat"), "UNIX-LISTEN:X0,fork,mode=0600",
                                       "UNIX-CONNECT:/tmp/.X11-unix/X" + number.decode("ascii")],
                                      cwd=session, start_new_session=True)
            ready(proxy, lambda: (session / "X0").exists(), "The private display proxy could not start")
            print(f"FBA UI: {app_id} / UID {os.getuid()} / dedicated nested X display :{number.decode('ascii')}", flush=True)
            while helper.poll() is None:
                if xephyr.poll() is not None or proxy.poll() is not None:
                    raise RuntimeError("The dedicated app display closed unexpectedly")
                time.sleep(0.1)
            return helper.returncode
    finally:
        stop(xephyr)
        stop(proxy)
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


def main():
    def cancelled(_signum, _frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, cancelled)
    signal.signal(signal.SIGHUP, cancelled)
    try:
        if len(sys.argv) != 2:
            raise ValueError("Usage: fba-gui.py <installed-app-id>")
        return launch(sys.argv[1])
    except KeyboardInterrupt:
        return 130
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"fba run: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
