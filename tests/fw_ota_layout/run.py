"""Build and run the OTA layout check host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'fw_ota_layout'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_fw_ota_layout'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'components/fw_ota'),
                str(ROOT / 'tests/fw_ota_layout/test_fw_ota_layout.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
