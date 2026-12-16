"""Validate TV-B-Gone's data dependency: the universal tv.ir database parses
and contains "Power" records to sweep. Pure-C counter under ASan/UBSan, plus a
check against the real shipped tv.ir."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'tv_b_gone'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_ir_power'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                str(ROOT / 'tests/tv_b_gone/test_ir_power.c'), '-o', str(exe)], check=True)
tv_ir = ROOT / 'sdcard' / 'infrared' / 'assets' / 'tv.ir'
sys.exit(subprocess.run([str(exe), str(tv_ir)]).returncode)
