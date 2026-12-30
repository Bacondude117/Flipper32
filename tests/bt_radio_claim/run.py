"""Bluetooth radio claim: counting logic (ASan/UBSan) plus the wiring that uses it."""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build_feature_tests' / 'bt_radio_claim'
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / 'test_bt_radio_claim'
subprocess.run(['gcc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', str(ROOT / 'components/btshim'),
                str(ROOT / 'tests/bt_radio_claim/test_bt_radio_claim.c'), '-o', str(exe)], check=True)
rc = subprocess.run([str(exe)]).returncode
if rc:
    sys.exit(rc)


def body(src, signature):
    start = src.index(signature)
    return src[start:src.index('\n}\n', start)]


bt = (ROOT / 'components/btshim/btshim.c').read_text(encoding='utf-8')
start = body(bt, 'FuriHalBleProfileBase* bt_profile_start(\n')
assert 'profile_template != ble_profile_serial' in start and 'bt_radio_claim(bt)' in start, \
    'app profiles must claim the radio'
assert 'bt_radio_release(bt)' in start, 'a failed profile start must release its claim'
restore = body(bt, 'bool bt_profile_restore_default(Bt* bt)')
assert 'bt_radio_release(bt)' in restore, 'restoring the default profile must release the claim'
claim = body(bt, 'bool bt_radio_claim(Bt* bt)')
assert 'bt_start_stack(bt)' in claim, 'a claim must bring the stack up'
# The handover waits on the Wi-Fi service, which waits on the BT thread: the BT
# service loop must never call it.
loop = bt[bt.index('/* ---- Service main loop ---- */'):]
assert 'bt_radio_claim' not in loop and 'radio_handover_cb' not in loop

wifi = (ROOT / 'components/wifi/wifi_service.c').read_text(encoding='utf-8')
disable = body(wifi, 'static void wifi_do_disable(Wifi* wifi)')
assert 'bt_start_stack(' not in disable and 'bt_set_settings(' not in disable, \
    'turning Wi-Fi off must leave Bluetooth off unless explicitly requested'
reload_keys = body(bt, 'static void bt_handle_reload_keys_settings(Bt* bt)')
assert re.search(
    r'bt_settings_load\(&bt->bt_settings\);\s*'
    r'if\(bt->bt_settings.enabled && furi_hal_bt_is_available\(\)\)\s*\{'
    r'[^}]*bt_start_application\(bt\);', reload_keys), \
    'remounting storage must load the Bluetooth preference before starting BLE'
assert 'bt_set_radio_handover_callback(bt, wifi_bt_radio_handover, wifi)' in wifi
hand = body(wifi, 'static bool wifi_bt_radio_handover(bool claim, void* context)')
assert 'wifi_disable(wifi)' in hand and 'wifi_enable(wifi)' in hand

# Apps that drive the BLE controller directly must claim around it.
for rel in ['applications/main/ble_spam/ble_spam_hal.c',
            'applications/main/ble_spam/ble_walk_hal.c',
            'applications/main/nfc/chameleon/chameleon.c']:
    src = (ROOT / rel).read_text(encoding='utf-8')
    assert src.count('bt_radio_claim(') >= 1 and src.count('bt_radio_release(') >= 1, rel
print('Radio claim wired into btshim, Wi-Fi and direct BLE apps')
