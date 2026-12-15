"""Build and run the Boot Sniffer beacon engine host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / 'applications_user' / 'boot_sniffer'
OUT = ROOT / 'build_feature_tests' / 'boot_sniffer'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_pmf_engine'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(APP),
                str(APP / 'pmf_engine.c'), str(APP / 'pmf_logic.c'),
                str(ROOT / 'tests/boot_sniffer/test_pmf_engine.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
