"""Build and run the PMKID / deauth detector engine host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'applications_user' / 'pmkid_detector'
OUT = ROOT / 'build_feature_tests' / 'pmkid'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_pmkid_engine'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(APP),
                str(APP / 'pmkid_engine.c'),
                str(ROOT / 'tests/pmkid/test_pmkid_engine.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
