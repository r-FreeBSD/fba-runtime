#!/usr/bin/env python3
"""Create an original calibration PNG in a NEW, synthetic Imagine gallery."""
import binascii
import hashlib
import json
from pathlib import Path
import sqlite3
import struct
import sys
import zlib


def png_bytes(width=640, height=400):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', binascii.crc32(kind + data) & 0xffffffff)
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend((x * 255 // (width - 1), y * 255 // (height - 1), 220 if (x // 80 + y // 80) % 2 else 60))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b'')


def create(directory):
    directory.mkdir(mode=0o700, parents=True, exist_ok=False)
    images = directory / 'images'
    images.mkdir(mode=0o700)
    name = 'imagine-00000000000040008000000000000001.png'
    content = png_bytes()
    (images / name).write_bytes(content)
    (images / name).chmod(0o600)
    history = {'prompt': {'2': {'2': {'inputs': {'text': 'Synthetic calibration chart — PNG export test, not AI generation'}}}}}
    with sqlite3.connect(directory / 'imagine.db') as db:
        db.execute('CREATE TABLE gallery_items (id TEXT PRIMARY KEY, prompt_id TEXT NOT NULL, filename TEXT NOT NULL, subfolder TEXT NOT NULL DEFAULT "", image_type TEXT NOT NULL DEFAULT "output", history_entry TEXT NOT NULL, favorite INTEGER NOT NULL DEFAULT 0, created_at TEXT NOT NULL)')
        db.execute('INSERT INTO gallery_items VALUES (?,?,?,?,?,?,?,?)', ('fba-export-test', 'fba-export-test', name, '', 'imagine', json.dumps(history), 0, '2026-12-30T00:00:00Z'))
    (directory / 'imagine.db').chmod(0o600)
    return {'filename': name, 'sha256': hashlib.sha256(content).hexdigest(), 'width': 640, 'height': 400, 'bytes': len(content)}


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: make-fixture.py <NEW-private-config-directory/Imagine>')
    print(json.dumps(create(Path(sys.argv[1])), indent=2))
