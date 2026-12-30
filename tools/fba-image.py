#!/usr/bin/env python3
"""Ordinary-user, image-only Oqelith portal. Never expose the host control socket."""
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import selectors
import socket
import stat
import sys
import threading
import time

CPU_MODEL = "z-image-turbo-Q4_0"
GPU_MODEL = "qwen-image-2512-Q4_K_M"
MODELS = {CPU_MODEL, GPU_MODEL}
MAX_REQUEST = 32768
MAX_RESPONSE = 8 * 1024 * 1024

_spec = importlib.util.spec_from_file_location("fba_file_portal", Path(__file__).with_name("fba-portal.py"))
_peer = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_peer)


def frame(connection, limit, deadline, cancel=None):
    # Reading only this frame avoids consuming a cancellation behind the request.
    data = bytearray()
    with selectors.DefaultSelector() as selector:
        selector.register(connection, selectors.EVENT_READ)
        if cancel is not None:
            selector.register(cancel, selectors.EVENT_READ)
        while len(data) <= limit:
            events = selector.select(max(0, deadline - time.monotonic()))
            if not events:
                raise TimeoutError("Image request timed out")
            if cancel is not None and any(key.fileobj is cancel for key, _ in events):
                raise ConnectionAbortedError("Image request cancelled")
            chunk = connection.recv(1, socket.MSG_PEEK)
            if not chunk:
                raise ConnectionAbortedError("Image connection closed")
            # Peek a bounded block, then consume exactly through the first newline.
            chunk = connection.recv(min(65536, limit + 1 - len(data)), socket.MSG_PEEK)
            end = chunk.find(b"\n")
            count = end + 1 if end >= 0 else len(chunk)
            data.extend(connection.recv(count))
            if end >= 0:
                return json.loads(data)
    raise ValueError("Image frame too large")


def send(connection, value):
    connection.sendall(json.dumps(value, allow_nan=False, separators=(",", ":")).encode() + b"\n")


def image_request(value, gpu):
    if set(value) - {"type", "model", "task", "prompt", "negative", "params", "source_png"}:
        raise ValueError("Unsupported image fields")
    model = value.get("model")
    if model not in (MODELS if gpu else {CPU_MODEL}) or value.get("task") not in ("image", "logo"):
        raise ValueError("Image model or task is not permitted")
    prompt, negative = value.get("prompt"), value.get("negative", "")
    if not isinstance(prompt, str) or not 1 <= len(prompt) <= 2000 or not isinstance(negative, str) or len(negative) > 2000:
        raise ValueError("Image prompt is outside the permitted size")
    params = value.get("params", {})
    if not isinstance(params, dict) or set(params) - {"width", "height", "steps", "cfg", "seed", "strength", "mask_png", "expand_left", "expand_right", "expand_top", "expand_bottom"}:
        raise ValueError("Unsupported image parameters")
    if value.get("source_png") is not None or params.get("mask_png") is not None or any(params.get(k, 0) not in (0, None) for k in ("strength", "expand_left", "expand_right", "expand_top", "expand_bottom")):
        raise ValueError("This portal permits text-to-image only")
    clean = {}
    for key in ("width", "height"):
        number = params.get(key) if params.get(key) is not None else 512
        if type(number) is not int or not 64 <= number <= 1024 or number % 8:
            raise ValueError("Image dimensions must be multiples of eight from 64 to 1024")
        clean[key] = number
    steps, cfg, seed = (params.get(k) if params.get(k) is not None else default for k, default in (("steps", 8), ("cfg", 1), ("seed", -1)))
    if type(steps) is not int or not 1 <= steps <= 50 or type(cfg) not in (int, float) or not math.isfinite(cfg) or not 0 <= cfg <= 20 or type(seed) is not int or not -1 <= seed < 2**63:
        raise ValueError("Invalid image sampling parameters")
    clean.update(steps=steps, cfg=cfg, seed=seed)
    return dict(type="imagine" if gpu else "imagine_cpu", model=model, task=value["task"], prompt=prompt, negative=negative, params=clean)


class Portal:
    def __init__(self, app_id, endpoint, gpu=False):
        self.app_id, self.endpoint, self.gpu = app_id, endpoint, gpu
        self.generation = threading.Lock()
        self.connections = threading.BoundedSemaphore(4)
        self.used = set()
        self.used_lock = threading.Lock()

    def host(self):
        connection = socket.socket(socket.AF_UNIX)
        connection.settimeout(10)
        try:
            connection.connect(self.endpoint)
            if _peer.peer_uid(connection) != os.getuid():
                raise PermissionError("Oqelith must run as the desktop user")
            send(connection, dict(type="negotiate", versions=[3], app="fba/" + self.app_id))
            result = frame(connection, MAX_REQUEST, time.monotonic() + 10)
            if result.get("type") != "negotiated" or result.get("version") != 3:
                raise ValueError("Oqelith image protocol is unavailable")
            return connection
        except BaseException:
            connection.close()
            raise

    def request(self, value):
        with self.host() as host:
            send(host, value)
            return frame(host, MAX_REQUEST, time.monotonic() + 30)

    def handle(self, app):
        try:
            if _peer.peer_uid(app) != os.getuid():
                raise PermissionError("Image portal peer mismatch")
            app.settimeout(10)
            hello = frame(app, MAX_REQUEST, time.monotonic() + 10)
            offered = hello.get("versions")
            if hello.get("type") != "negotiate" or not isinstance(offered, list) or not offered or len(offered) > 6 or any(type(v) is not int for v in offered):
                raise ValueError("Invalid image protocol negotiation")
            version = next((v for v in (3, 1) if v in offered), None)
            if version is None:
                raise ValueError("Image protocol version is unavailable")
            send(app, dict(type="negotiated", version=version, process_id=os.getpid()))
            value = frame(app, MAX_REQUEST, time.monotonic() + 30)
            kind = value.get("type")
            if version < 3 and kind not in ("list_models", "release_model"):
                raise ValueError("Image operations require protocol version 3")
            if kind == "image_defaults":
                result = self.request(dict(type=kind, cpu=True if not self.gpu else value.get("cpu")))
                profile = result.get("profile", {})
                if result.get("type") != "image_defaults" or profile.get("model") not in (MODELS if self.gpu else {CPU_MODEL}):
                    raise ValueError("No permitted image model is available")
                send(app, result)
            elif kind == "list_models":
                result = self.request(dict(type=kind))
                if result.get("type") != "models" or not isinstance(result.get("ids"), list):
                    raise ValueError("Image models are unavailable")
                send(app, dict(type="models", ids=[m for m in result["ids"] if m in (MODELS if self.gpu else {CPU_MODEL})]))
            elif kind == "release_model":
                model = value.get("model")
                with self.used_lock:
                    if model not in self.used:
                        raise ValueError("Only this session's image model may be released")
                result = self.request(dict(type=kind, model=model))
                if result != dict(type="model_released", model=model):
                    raise ValueError("The image model could not be released")
                send(app, result)
            elif kind == "imagine":
                request = image_request(value, self.gpu)
                if not self.generation.acquire(blocking=False):
                    raise ValueError("This app already has an image request running")
                try:
                    with self.host() as host:
                        with self.used_lock:
                            self.used.add(request["model"])
                        send(host, request)
                        deadline = time.monotonic() + 900
                        while True:
                            result = frame(host, MAX_RESPONSE, deadline, cancel=app)
                            if result.get("type") not in ("image_step", "image", "done"):
                                raise ValueError("Image generation failed; check the host Oqelith service")
                            send(app, result)
                            if result["type"] in ("image", "done"):
                                return
                finally:
                    self.generation.release()
            else:
                raise ValueError("This Oqelith operation is not permitted")
        except (OSError, ValueError, TypeError, KeyError, AttributeError):
            try:
                send(app, dict(type="error", message="Image request denied or unavailable. Check the app permissions and host Oqelith service."))
            except OSError:
                pass
        finally:
            app.close()
            self.connections.release()

    def serve(self, path):
        parent = path.parent.lstat()
        if os.getuid() == 0 or not stat.S_ISDIR(parent.st_mode) or parent.st_uid != os.getuid() or parent.st_mode & 0o077:
            raise PermissionError("The image portal needs an ordinary user's private session directory")
        with socket.socket(socket.AF_UNIX) as server:
            server.bind(str(path))
            path.chmod(0o600)
            server.listen(4)
            while True:
                app, _ = server.accept()
                if self.connections.acquire(blocking=False):
                    threading.Thread(target=self.handle, args=(app,), daemon=True).start()
                else:
                    app.close()


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{2,127}", sys.argv[1]) or (len(sys.argv) == 4 and sys.argv[3] != "--gpu"):
        sys.exit("Usage: fba-image.py APP_ID PRIVATE_SOCKET [--gpu]")
    endpoint = os.environ.get("SHAREDAI_SOCKET")
    if not endpoint:
        runtime = os.environ.get("XDG_RUNTIME_DIR", "")
        if not runtime.startswith("/"):
            sys.exit("Start Oqelith in this desktop session or set SHAREDAI_SOCKET")
        endpoint = str(Path(runtime) / "sharedai/ipc.sock")
    Portal(sys.argv[1], endpoint, gpu=len(sys.argv) == 4).serve(Path(sys.argv[2]))
