#!/usr/bin/env python3
"""Verify a user-approved Imagine PNG export without modifying either file."""
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import sys


def verify(original, exported):
    hashes = []
    for path in (original, exported):
        entry = path.lstat()
        if not stat.S_ISREG(entry.st_mode) or entry.st_size > 64 * 1024 * 1024:
            raise ValueError('Expected a regular PNG no larger than the portal limit')
        with path.open('rb') as file:
            header = file.read(24)
            if len(header) != 24 or header[:8] != b'\x89PNG\r\n\x1a\n' or header[12:16] != b'IHDR':
                raise ValueError('Expected a PNG image')
            file.seek(0)
            hashes.append(hashlib.file_digest(file, 'sha256').hexdigest())
    if hashes[0] != hashes[1]:
        raise ValueError('Export bytes differ from the original PNG')
    entry = exported.stat()
    if entry.st_uid != os.getuid() or stat.S_IMODE(entry.st_mode) != 0o600:
        raise ValueError('Export must belong to this user with mode 0600')
    return {'sha256': hashes[0], 'bytes': entry.st_size, 'width': struct.unpack('>II', header[16:24])[0],
            'height': struct.unpack('>II', header[16:24])[1], 'uid': entry.st_uid, 'mode': '0600', 'exact_bytes': True}


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('Usage: verify-export.py <original-private-PNG> <exported-PNG>')
    try:
        print(json.dumps(verify(Path(sys.argv[1]), Path(sys.argv[2])), indent=2))
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))
