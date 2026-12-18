"""Apps must not reset the device when Bluetooth or USB is held by something else.

Found in a review of radio/USB ownership changes: with Wi-Fi on (BLE stack down)
or qFlipper mode on (USB composite installed) these calls fail, and wrapping
them in furi_check() turned a busy radio into a device reset."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
fails = []


def src(rel):
    return (ROOT / rel).read_text(encoding='utf-8')


def forbid(rel, pattern, why):
    if re.search(pattern, src(rel)):
        fails.append(f'{rel}: {why}')


FINDMY = 'applications_user/FindMyFlipper/FindMyFlipper'
for rel in [f'{FINDMY}/findmy.c', f'{FINDMY}/findmy_state.c',
            f'{FINDMY}/scenes/findmy_scene_main.c', f'{FINDMY}/scenes/findmy_scene_config_mac.c']:
    forbid(rel, r'furi_check\(\s*furi_hal_bt_extra_beacon_(start|stop)\(',
           'beacon start/stop fails while Bluetooth is off')
main = src(f'{FINDMY}/scenes/findmy_scene_main.c')
bg = main[main.index('case FindMyMainEventBackground:'):main.index('case FindMyMainEventConfig:')]
if 'findmy_beacon_start()' not in bg or bg.index('findmy_beacon_start()') > bg.index('view_dispatcher_stop'):
    fails.append('FindMy: "run in background" must check the beacon started before leaving')

TOTP = 'applications_user/flipper-zero_authenticator/totp/workers'
forbid(f'{TOTP}/bt_type_code/bt_type_code.c', r'furi_check\(\s*context->ble_hid_profile\s*\)',
       'Bluetooth profile start can fail')
usb = f'{TOTP}/usb_type_code/usb_type_code.c'
forbid(usb, r'furi_hal_usb_unlock\(\)', 'must not take USB away from an RPC session')
forbid(usb, r'furi_hal_usb_set_config\(', 'legacy set_config fails while qFlipper mode is on; use the lease')
if 'furi_hal_usb_lease_acquire(' not in src(usb) or 'furi_hal_usb_lease_release(' not in src(usb):
    fails.append(f'{usb}: USB lease not used')

forbid('applications/system/js_app/modules/js_blebeacon.c',
       r'furi_check\(\s*furi_hal_bt_extra_beacon_(start|stop)\(', 'teardown restore is best effort')

api = src('components/flipper_application/flipper_application/firmware_api.c')
for sym in ['bt_radio_claim', 'bt_radio_release']:
    if f'(uint32_t){sym} }}' not in api:
        fails.append(f'firmware_api.c: {sym} not exported to FAPs')

# Build guards found by the same review: an app whose symbols are not all
# exported cannot load, and nested app folders were never rebuilt for releases.
fap = src('buildFap.sh')
if 'check_fap_symbols.py" "$API_FILE" "$BUILD_DIR/undef_syms.txt" || true\n    elif' not in fap:
    fails.append('buildFap.sh: a missing symbol must fail the app build (plugins excepted)')
sd = src('tools/build_sd_apps.sh')
if '"$d"*/application.fam' not in sd:
    fails.append('tools/build_sd_apps.sh: nested app folders are not built')

if fails:
    print('\n'.join(fails))
    sys.exit(1)
print('Apps handle a busy Bluetooth radio and USB port without resetting')
