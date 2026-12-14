# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the extracted fwprep on local copies of the prepared phone cache."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(1048576), b''):
            h.update(chunk)
    return h.digest()


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    files = []
    for suffix in ('', '.05', '.06'):
        name = 'dyld_shared_cache_arm64e' + suffix
        files.append(root / name)
        shutil.copyfile(Path(sys.argv[1]) / name, files[-1])
    cmd = ['./fwprep', 'cache', '-screen-only', tmp]
    before = list(map(digest, files))
    stamp = root / 'idroid-screen-v6'
    subprocess.run(cmd, check=True)
    after = list(map(digest, files))
    assert stamp.is_file() and before[0] == after[0]
    backups = [(p, root / (p.name + '.before-screen-v6')) for p in files[1:]]
    assert all(b.exists() for p, b in backups), 'expected pre-v6 input'
    subprocess.run(cmd, check=True)
    assert after == list(map(digest, files))
    for p, b in backups:
        b.replace(p)
    stamp.unlink()
    assert before == list(map(digest, files))
    print('migration, retry and rollback passed')
    files[1].write_bytes(b'bad')
    assert subprocess.run(cmd).returncode != 0
    assert not stamp.exists() and digest(files[2]) == before[2]
    print('rejected invalid caller without changing adapter')
