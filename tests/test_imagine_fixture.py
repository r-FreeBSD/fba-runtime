"""Original PNG fixture and non-destructive gallery setup boundary."""
import importlib.util
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest
import zlib

spec = importlib.util.spec_from_file_location('fixture', Path(__file__).resolve().parents[1] / 'examples/imagine/make-fixture.py')
fixture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)


class ImagineFixtureTests(unittest.TestCase):
    def test_png_is_decodable_and_gallery_is_never_replaced(self):
        import binascii
        with tempfile.TemporaryDirectory() as work:
            directory = Path(work) / 'Imagine'
            report = fixture.create(directory)
            self.assertRegex(report['filename'], r'^imagine-[0-9a-f]{32}\.png$')
            data = (directory / 'images' / report['filename']).read_bytes()
            self.assertEqual(data[:8], b'\x89PNG\r\n\x1a\n')
            offset, pixels = 8, b''
            while offset < len(data):
                size = struct.unpack('>I', data[offset:offset+4])[0]
                kind = data[offset+4:offset+8]
                payload = data[offset+8:offset+8+size]
                crc = struct.unpack('>I', data[offset+8+size:offset+12+size])[0]
                self.assertEqual(crc, binascii.crc32(kind+payload) & 0xffffffff)
                if kind == b'IDAT': pixels += payload
                offset += size+12
            self.assertEqual(len(zlib.decompress(pixels)), 400*(1+640*3))
            with sqlite3.connect(directory / 'imagine.db') as db:
                self.assertEqual(db.execute('SELECT filename FROM gallery_items').fetchone()[0], report['filename'])
            with self.assertRaises(FileExistsError): fixture.create(directory)
            self.assertEqual((directory / 'images' / report['filename']).read_bytes(), data)

    def test_export_verifier_checks_bytes_and_private_file_mode(self):
        spec = importlib.util.spec_from_file_location('verifier', Path(__file__).resolve().parents[1] / 'examples/imagine/verify-export.py')
        verifier = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(verifier)
        with tempfile.TemporaryDirectory() as work:
            original, exported = Path(work)/'original.png', Path(work)/'exported.png'
            original.write_bytes(fixture.png_bytes())
            exported.write_bytes(original.read_bytes())
            exported.chmod(0o600)
            self.assertTrue(verifier.verify(original, exported)['exact_bytes'])
            exported.chmod(0o644)
            with self.assertRaises(ValueError): verifier.verify(original, exported)
            exported.chmod(0o600)
            exported.write_bytes(original.read_bytes()+b'changed')
            with self.assertRaises(ValueError): verifier.verify(original, exported)


if __name__ == '__main__':
    unittest.main(verbosity=2)
