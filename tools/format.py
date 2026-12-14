#!/usr/bin/env python3
"""Apply the repository clang-format configuration to C++ source files."""
import shutil
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[1]
formatter = shutil.which('clang-format') or shutil.which('clang-format-19')
if not formatter:
    raise SystemExit('Install clang-format 19 or newer first.')
for directory in ('src', 'include', 'backends', 'examples', 'tests', 'tools'):
    files = sorted(p for p in (root / directory).rglob('*') if p.suffix in ('.cpp', '.hpp', '.h'))
    if files:
        subprocess.run([formatter, '-i', *map(str, files)], check=True, cwd=root)
