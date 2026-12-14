"""Build and run the SD sync URL builder host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'sd_update_url'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_sd_update_url'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'applications/main/wlan_app'),
                str(ROOT / 'tests/sd_update_url/test_sd_update_url.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
