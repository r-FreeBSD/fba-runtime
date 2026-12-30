"""Image policy checks; native peer/socket integration uses FreeBSD getpeereid."""
import importlib.util
import json
from pathlib import Path
import socket
import time
import unittest
import sys
import threading
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('image_portal', Path(__file__).resolve().parents[1] / 'tools/fba-image.py')
portal = importlib.util.module_from_spec(spec)
spec.loader.exec_module(portal)


class ImagePolicy(unittest.TestCase):
    def request(self, **fields):
        return dict(type='imagine', model=portal.CPU_MODEL, task='image', prompt='A blue sailboat', **fields)

    def test_cpu_verb_cannot_be_ignored_by_older_daemons(self):
        self.assertEqual(portal.image_request(self.request(), False)['type'], 'imagine_cpu')
        self.assertEqual(portal.image_request(self.request(), True)['type'], 'imagine')

    def test_gpu_model_needs_grant(self):
        value = self.request(); value['model'] = portal.GPU_MODEL
        with self.assertRaises(ValueError): portal.image_request(value, False)
        self.assertEqual(portal.image_request(value, True)['model'], portal.GPU_MODEL)

    def test_rejects_files_edits_and_unbounded_work(self):
        for fields in [dict(source_png='AA=='), dict(params={'mask_png': 'AA=='}), dict(params={'expand_left': 8}), dict(params={'width': 2048}), dict(params={'steps': 51}), dict(params={'cfg': float('nan')}), dict(params={'seed': True}), dict(path='/etc/passwd'), dict(prompt='x'*2001)]:
            value = self.request(); value.update(fields)
            with self.subTest(fields=fields), self.assertRaises(ValueError): portal.image_request(value, False)

    def test_sdk_optional_values(self):
        value = portal.image_request(self.request(params={'width':64,'height':64,'seed':None,'cfg':None,'steps':None,'strength':None}), False)
        self.assertEqual(value['params']['seed'], -1)

    def test_frames_are_bounded_and_preserve_next_frame(self):
        a, b = socket.socketpair()
        with a, b:
            b.sendall(b'{"type":"cancel"}\n{}\n')
            self.assertEqual(portal.frame(a, 100, time.monotonic()+1)['type'], 'cancel')
            self.assertEqual(portal.frame(a, 100, time.monotonic()+1), {})
            b.sendall(b'x'*101)
            with self.assertRaises(ValueError): portal.frame(a, 100, time.monotonic()+1)

    def test_cancellation_interrupts_service_wait(self):
        a,b = socket.socketpair(); c,d = socket.socketpair()
        with a,b,c,d:
            d.sendall(b'{"type":"cancel"}\n')
            with self.assertRaises(ConnectionAbortedError): portal.frame(a,100,time.monotonic()+1,cancel=c)


@unittest.skipUnless(sys.platform.startswith("freebsd"), "native FreeBSD peer credentials")
class NativeImageBoundary(unittest.TestCase):
    def call(self, service, value, version=3):
        app, broker = socket.socketpair()
        service.connections.acquire()
        thread = threading.Thread(target=service.handle, args=(broker,))
        thread.start()
        try:
            portal.send(app, dict(type="negotiate", versions=[version], app="untrusted-identity"))
            self.assertEqual(portal.frame(app, 1000, time.monotonic()+2)['type'], 'negotiated')
            portal.send(app, value)
            return portal.frame(app, 1000, time.monotonic()+2)
        finally:
            app.close(); thread.join(timeout=3)
            self.assertFalse(thread.is_alive())

    def test_control_operations_never_reach_host(self):
        service = portal.Portal('org.r-freebsd.Test', '/nonexistent')
        with patch.object(service, 'host', side_effect=AssertionError('host must not be contacted')):
            for kind in ('shutdown', 'register_models', 'get_model', 'remove_model', 'chat', 'transcribe_file', 'prepare', 'image_edit_defaults'):
                self.assertEqual(self.call(service, dict(type=kind))['type'], 'error')

    def test_defaults_force_cpu_without_gpu_permission(self):
        for gpu in (False, True):
            service = portal.Portal('org.r-freebsd.Test', '/nonexistent', gpu=gpu)
            response = dict(type='image_defaults', profile=dict(model=portal.CPU_MODEL, side=512, steps=8, cfg=1))
            with patch.object(service, 'request', return_value=response) as host:
                self.assertEqual(self.call(service, dict(type='image_defaults', cpu=None)), response)
                self.assertEqual(host.call_args.args[0]['cpu'], None if gpu else True)

    def test_model_list_is_filtered_and_release_is_scoped(self):
        service = portal.Portal('org.r-freebsd.Test', '/nonexistent')
        with patch.object(service, 'request', return_value=dict(type='models', ids=[portal.CPU_MODEL, portal.GPU_MODEL, 'private-host-model'])):
            self.assertEqual(self.call(service, dict(type='list_models'), version=1)['ids'], [portal.CPU_MODEL])
        with patch.object(service, 'host', side_effect=AssertionError('host must not be contacted')):
            self.assertEqual(self.call(service, dict(type='release_model', model=portal.CPU_MODEL))['type'], 'error')

    def test_missing_host_service_is_a_bounded_visible_failure(self):
        service = portal.Portal('org.r-freebsd.Test', '/nonexistent')
        self.assertEqual(self.call(service, dict(type='image_defaults'))['type'], 'error')

if __name__ == '__main__': unittest.main()
