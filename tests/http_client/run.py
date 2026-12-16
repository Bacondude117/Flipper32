"""Build and run the HTTP Client pure-logic host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'applications_user' / 'http_client'
OUT = ROOT / 'build_feature_tests' / 'http_client'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_http_util'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(APP),
                str(APP / 'http_util.c'),
                str(ROOT / 'tests/http_client/test_http_util.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
