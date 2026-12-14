"""Build and run the menu navigation host test with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'menu_nav'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_menu_nav'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'components/gui/modules'),
                str(ROOT / 'tests/menu_nav/test_menu_nav.c'), '-o', str(exe)], check=True)
sys.exit(subprocess.run([str(exe)]).returncode)
