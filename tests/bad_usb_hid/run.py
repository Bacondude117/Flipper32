"""Build and run the Bad USB HID backend host test (real bad_usb_hid.c, stubbed
Furi/BT, release-style furi_assert) with ASan/UBSan."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HELPERS = ROOT / 'applications' / 'main' / 'bad_usb' / 'helpers'
TEST = ROOT / 'tests' / 'bad_usb_hid'
OUT = ROOT / 'build_feature_tests' / 'bad_usb_hid'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_bad_usb_hid'
subprocess.run(['gcc', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(TEST / 'stubs'), '-I', str(HELPERS),
                str(HELPERS / 'bad_usb_hid.c'),
                str(TEST / 'test_bad_usb_hid.c'), '-o', str(exe)], check=True)
rc = subprocess.run([str(exe)]).returncode
if rc:
    sys.exit(rc)

# Worker side: a failed BLE start must surface as an error, not an endless
# "not connected" wait (ducky_script.c preload, after the USB-busy check).
src = (HELPERS / 'ducky_script.c').read_text(encoding='utf-8')
usb_busy = src.index('"USB busy: close other USB use"')
ble_fail = src.index('"Bluetooth failed to start"')
set_cb = src.index('bad_usb->hid->set_state_callback(bad_usb->hid_inst, bad_usb_hid_state_callback')
guard = src.rindex('BadUsbHidInterfaceBle && !bad_usb->hid_inst', 0, ble_fail)
assert usb_busy < guard < ble_fail < set_cb, 'BLE start failure guard missing or misplaced'
print('BLE start-failure guard present in preload')
