"""Build and run the crash record host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'crash_record'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_crash_record'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'main'),
                str(ROOT / 'tests/crash_record/test_crash_record.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
