"""Build and run the Archive text viewer helper test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'archive_text'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_archive_text'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'components/archive/archive/helpers'),
                str(ROOT / 'tests/archive_text/test_archive_text.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
