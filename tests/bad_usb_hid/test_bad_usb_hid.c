/* Host test for applications/main/bad_usb/helpers/bad_usb_hid.c.
 *
 * Regression for the crash decoded from a 2.1.6 crash.log:
 *   LoadProhibited in hid_ble_deinit (bad_usb_hid.c:278) <- bad_usb_worker.
 * When the Bluetooth HID profile fails to start, hid_ble_init() returns NULL;
 * the worker later calls deinit(NULL). furi_assert is compiled out in release
 * builds, so deinit dereferenced NULL. This test drives the real backend
 * through the worker's sequence with the profile start forced to fail.
 * Built with -fsanitize=address,undefined: a NULL dereference aborts the run. */
#include "bad_usb_hid.h"

#include <string.h>

#include <ble_hid/ble_hid.h>
#include <btshim.h>
#include <wifi.h>

/* ---- fakes ------------------------------------------------------------- */

struct FuriHalUsbInterface {
    int unused;
};
FuriHalUsbInterface usb_hid;

static char fake_bt_obj;
static char fake_profile_obj;
static bool fake_profile_start_fails;
static int record_opens, record_closes;
static int profile_starts, profile_restores;
static int status_cb_sets, status_cb_clears;
static int keys_path_custom, keys_path_default;
static bool fake_wifi_on, fake_bt_setting_on = true;
static int wifi_disables, wifi_enables, stack_starts, adv_starts;
/* Order of radio events, to check Wi-Fi is off before the BT stack starts. */
static char events[16];
static int n_events;
static void ev(char c) {
    if(n_events < (int)sizeof(events) - 1) events[n_events++] = c;
}

void* furi_record_open(const char* name) {
    (void)name;
    record_opens++;
    return &fake_bt_obj;
}
void furi_record_close(const char* name) {
    (void)name;
    record_closes++;
}
void furi_delay_ms(uint32_t ms) {
    (void)ms;
}

void bt_disconnect(Bt* bt) {
    (void)bt;
}
bool bt_is_enabled(Bt* bt) {
    (void)bt;
    return fake_bt_setting_on;
}
void bt_start_stack(Bt* bt) {
    (void)bt;
    stack_starts++;
    ev('S');
}
bool wifi_is_enabled(Wifi* wifi) {
    (void)wifi;
    return fake_wifi_on;
}
void wifi_disable(Wifi* wifi) {
    (void)wifi;
    fake_wifi_on = false;
    wifi_disables++;
    ev('d');
}
void wifi_enable(Wifi* wifi) {
    (void)wifi;
    fake_wifi_on = true;
    wifi_enables++;
    ev('e');
}
void bt_keys_storage_set_storage_path(Bt* bt, const char* path) {
    (void)bt;
    (void)path;
    keys_path_custom++;
}
void bt_keys_storage_set_default_path(Bt* bt) {
    (void)bt;
    keys_path_default++;
}
FuriHalBleProfileBase*
    bt_profile_start(Bt* bt, const FuriHalBleProfileTemplate* t, FuriHalBleProfileParams params) {
    (void)bt;
    (void)t;
    (void)params;
    profile_starts++;
    ev('P');
    return fake_profile_start_fails ? NULL : (FuriHalBleProfileBase*)&fake_profile_obj;
}
bool bt_profile_restore_default(Bt* bt) {
    (void)bt;
    profile_restores++;
    return true;
}
void bt_set_status_changed_callback(Bt* bt, BtStatusChangedCallback cb, void* context) {
    (void)bt;
    (void)context;
    if(cb)
        status_cb_sets++;
    else
        status_cb_clears++;
}

const FuriHalBleProfileTemplate* ble_profile_hid_ext = NULL;
void ble_hid_get_default_mac(uint8_t mac[GAP_MAC_ADDR_SIZE]) {
    for(int i = 0; i < GAP_MAC_ADDR_SIZE; i++) mac[i] = (uint8_t)(0x10 + i);
}
bool ble_hid_remove_pairing(void) {
    return true;
}
const char* furi_hal_version_get_name_ptr(void) {
    return "Test";
}
bool furi_hal_bt_start_advertising(void) {
    adv_starts++;
    return true;
}

#define FAKE_BOOL1(name, T) \
    bool name(FuriHalBleProfileBase* p, T a) { \
        (void)p;                                \
        (void)a;                                \
        return true;                            \
    }
FAKE_BOOL1(ble_profile_hid_kb_press, uint16_t)
FAKE_BOOL1(ble_profile_hid_kb_release, uint16_t)
FAKE_BOOL1(ble_profile_hid_mouse_press, uint8_t)
FAKE_BOOL1(ble_profile_hid_mouse_release, uint8_t)
FAKE_BOOL1(ble_profile_hid_mouse_scroll, int8_t)
FAKE_BOOL1(ble_profile_hid_consumer_key_press, uint16_t)
FAKE_BOOL1(ble_profile_hid_consumer_key_release, uint16_t)
bool ble_profile_hid_kb_release_all(FuriHalBleProfileBase* p) {
    (void)p;
    return true;
}
bool ble_profile_hid_mouse_release_all(FuriHalBleProfileBase* p) {
    (void)p;
    return true;
}
bool ble_profile_hid_consumer_key_release_all(FuriHalBleProfileBase* p) {
    (void)p;
    return true;
}
bool ble_profile_hid_mouse_move(FuriHalBleProfileBase* p, int8_t dx, int8_t dy) {
    (void)p;
    (void)dx;
    (void)dy;
    return true;
}
uint8_t ble_profile_hid_get_led_state(FuriHalBleProfileBase* p) {
    (void)p;
    return 0;
}

/* USB side: linked but not exercised by these cases. */
bool furi_hal_usb_lease_acquire(const char* o, FuriHalUsbInterface** prev) {
    (void)o;
    *prev = NULL;
    return true;
}
bool furi_hal_usb_lease_release(const char* o, FuriHalUsbInterface* prev) {
    (void)o;
    (void)prev;
    return true;
}
bool furi_hal_usb_set_config_for_owner(const char* o, FuriHalUsbInterface* i, void* c) {
    (void)o;
    (void)i;
    (void)c;
    return true;
}
bool furi_hal_usb_hid_release_for_owner(const char* o) {
    (void)o;
    return true;
}
void furi_hal_hid_set_state_callback(HidStateCallback cb, void* ctx) {
    (void)cb;
    (void)ctx;
}
bool furi_hal_hid_is_connected(void) {
    return false;
}
bool furi_hal_hid_kb_press(uint16_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_kb_release(uint16_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_kb_release_all(void) {
    return true;
}
bool furi_hal_hid_mouse_press(uint8_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_mouse_release(uint8_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_mouse_scroll(int8_t d) {
    (void)d;
    return true;
}
bool furi_hal_hid_mouse_move(int8_t dx, int8_t dy) {
    (void)dx;
    (void)dy;
    return true;
}
bool furi_hal_hid_consumer_key_press(uint16_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_consumer_key_release(uint16_t b) {
    (void)b;
    return true;
}
bool furi_hal_hid_consumer_key_release_all(void) {
    return true;
}
uint8_t furi_hal_hid_get_led_state(void) {
    return 0;
}

/* ---- test harness ------------------------------------------------------ */

static int failures;
#define CHECK(cond, msg)                                   \
    do {                                                   \
        if(!(cond)) {                                      \
            printf("FAIL: %s (line %d)\n", msg, __LINE__); \
            failures++;                                    \
        }                                                  \
    } while(0)

static void reset_counters(void) {
    record_opens = record_closes = 0;
    profile_starts = profile_restores = 0;
    status_cb_sets = status_cb_clears = 0;
    keys_path_custom = keys_path_default = 0;
    wifi_disables = wifi_enables = stack_starts = adv_starts = 0;
    fake_wifi_on = false;
    fake_bt_setting_on = true;
    n_events = 0;
    events[0] = '\0';
}

static int state_cb_calls;
static bool state_cb_last;
static void state_cb(bool state, void* ctx) {
    (void)ctx;
    state_cb_calls++;
    state_cb_last = state;
}

/* The worker's lifecycle: init, register the state callback, release keys,
 * clear the callback, deinit (ducky_script.c bad_usb_worker exit path). */
static void run_worker_lifecycle(const BadUsbHidApi* api, void** out_inst) {
    BadUsbHidConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    api->adjust_config(&cfg);
    void* inst = api->init(&cfg);
    if(out_inst) *out_inst = inst;
    api->set_state_callback(inst, state_cb, NULL);
    api->release_all(inst);
    (void)api->is_connected(inst);
    (void)api->get_led_state(inst);
    api->set_state_callback(inst, NULL, NULL);
    api->deinit(inst);
}

static void test_ble_start_failure_teardown_is_safe(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    state_cb_calls = 0;
    fake_profile_start_fails = true;

    void* inst = (void*)1;
    run_worker_lifecycle(api, &inst); /* crashed here before the fix */

    CHECK(inst == NULL, "failed BLE start returns NULL instance");
    CHECK(profile_starts == 1, "profile start attempted once");
    CHECK(record_opens == record_closes, "BT record open/close balanced after failure");
    CHECK(state_cb_calls == 1 && state_cb_last == false, "UI told 'not connected'");
    CHECK(profile_restores == 0, "nothing to restore when the profile never started");
    CHECK(keys_path_default == 1, "keys storage path restored after failure");
}

static void test_ble_success_then_deinit_restores_default(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    fake_profile_start_fails = false;

    void* inst = NULL;
    run_worker_lifecycle(api, &inst);

    CHECK(inst != NULL, "BLE start returns an instance");
    CHECK(record_opens == 2 && record_closes == 2, "BT and Wi-Fi records opened and closed once");
    CHECK(profile_restores == 1, "default BT profile restored on exit");
    CHECK(keys_path_custom == 1 && keys_path_default == 1, "keys storage path restored");
    CHECK(status_cb_sets == 1 && status_cb_clears == 1, "status callback set then cleared");
}

static void test_ble_deinit_null_directly(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    api->deinit(NULL);
    CHECK(record_closes == 0, "deinit(NULL) touches nothing");
}

/* Wi-Fi on: the BT stack is down and the Bluetooth setting is off. */
static void test_ble_with_wifi_on_pauses_and_resumes_wifi(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    fake_profile_start_fails = false;
    fake_wifi_on = true;
    fake_bt_setting_on = false;

    void* inst = NULL;
    run_worker_lifecycle(api, &inst);
    events[n_events] = '\0';

    CHECK(inst != NULL, "BLE starts while Wi-Fi was on");
    CHECK(wifi_disables == 1 && wifi_enables == 1, "Wi-Fi paused then resumed");
    CHECK(strcmp(events, "dSPe") == 0, "Wi-Fi off, stack up, profile, Wi-Fi back on");
    CHECK(adv_starts >= 1, "advertises even with the Bluetooth setting off");
    CHECK(fake_wifi_on, "Wi-Fi left as the user had it");
    CHECK(record_opens == record_closes, "records balanced");
}

static void test_ble_failure_with_wifi_on_resumes_wifi(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    fake_profile_start_fails = true;
    fake_wifi_on = true;

    void* inst = (void*)1;
    run_worker_lifecycle(api, &inst);

    CHECK(inst == NULL, "failed start returns NULL");
    CHECK(wifi_disables == 1 && wifi_enables == 1, "Wi-Fi resumed after a failed start");
    CHECK(fake_wifi_on, "Wi-Fi back on");
    CHECK(record_opens == record_closes, "records balanced");
}

static void test_ble_with_wifi_off_leaves_wifi_alone(void) {
    const BadUsbHidApi* api = bad_usb_hid_get_interface(BadUsbHidInterfaceBle);
    reset_counters();
    fake_profile_start_fails = false;

    run_worker_lifecycle(api, NULL);

    CHECK(wifi_disables == 0 && wifi_enables == 0, "Wi-Fi untouched");
    CHECK(stack_starts == 1, "BT stack start requested (no-op when running)");
}

int main(void) {
    test_ble_with_wifi_on_pauses_and_resumes_wifi();
    test_ble_failure_with_wifi_on_resumes_wifi();
    test_ble_with_wifi_off_leaves_wifi_alone();
    test_ble_start_failure_teardown_is_safe();
    test_ble_success_then_deinit_restores_default();
    test_ble_deinit_null_directly();
    if(failures) {
        printf("%d CHECK(s) FAILED\n", failures);
        return 1;
    }
    printf("ALL Bad USB HID backend tests passed\n");
    return 0;
}
