/* Host test for the Boot Sniffer beacon engine: real 802.11 beacon and
 * data frames in, findings out. Every frame is copied into a heap buffer
 * of exactly its length, so ASan reports any read past the end. */
#include "pmf_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond)                                                     \
    do {                                                                \
        if(!(cond)) {                                                   \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                 \
        }                                                               \
    } while(0)

typedef struct {
    uint8_t b[512];
    size_t n;
} Frame;

static const uint8_t BSSID_A[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

static void fr_begin(Frame* f, const uint8_t bssid[6], uint16_t cap) {
    memset(f, 0, sizeof(*f));
    f->b[0] = 0x80; /* beacon */
    memset(f->b + 4, 0xff, 6); /* DA broadcast */
    memcpy(f->b + 10, bssid, 6); /* SA = BSSID */
    memcpy(f->b + 16, bssid, 6); /* BSSID */
    f->b[32] = 0x64; /* beacon interval 100 TU */
    f->b[34] = cap & 0xff;
    f->b[35] = cap >> 8;
    f->n = 36;
}

static void fr_ie(Frame* f, uint8_t tag, const uint8_t* body, uint8_t len) {
    f->b[f->n++] = tag;
    f->b[f->n++] = len;
    memcpy(f->b + f->n, body, len);
    f->n += len;
}

static void fr_ssid(Frame* f, const char* s) {
    fr_ie(f, 0, (const uint8_t*)s, (uint8_t)strlen(s));
}

/* RSN body: CCMP group + 1 CCMP pairwise + the given AKMs + caps,
 * optionally followed by PMKID count 0 and a BIP group mgmt cipher. */
static uint8_t rsn_body(uint8_t* o, const uint8_t* akms, int nakm, uint16_t caps, int bip) {
    uint8_t p = 0;
    o[p++] = 1;
    o[p++] = 0;
    o[p++] = 0x00;
    o[p++] = 0x0F;
    o[p++] = 0xAC;
    o[p++] = 4;
    o[p++] = 1;
    o[p++] = 0;
    o[p++] = 0x00;
    o[p++] = 0x0F;
    o[p++] = 0xAC;
    o[p++] = 4;
    o[p++] = (uint8_t)nakm;
    o[p++] = 0;
    for(int i = 0; i < nakm; i++) {
        o[p++] = 0x00;
        o[p++] = 0x0F;
        o[p++] = 0xAC;
        o[p++] = akms[i];
    }
    o[p++] = caps & 0xff;
    o[p++] = caps >> 8;
    if(bip) {
        o[p++] = 0;
        o[p++] = 0; /* PMKID count */
        o[p++] = 0x00;
        o[p++] = 0x0F;
        o[p++] = 0xAC;
        o[p++] = 6; /* BIP */
    }
    return p;
}

static void fr_rsn(Frame* f, const uint8_t* akms, int nakm, uint16_t caps, int bip) {
    uint8_t body[64];
    uint8_t n = rsn_body(body, akms, nakm, caps, bip);
    fr_ie(f, 48, body, n);
}

/* WPS vendor IE. state / locked < 0 = attribute absent. */
static void fr_wps(Frame* f, int state, int locked) {
    uint8_t o[32];
    uint8_t p = 0;
    o[p++] = 0x00;
    o[p++] = 0x50;
    o[p++] = 0xF2;
    o[p++] = 0x04;
    o[p++] = 0x10; /* Version attr 0x104A */
    o[p++] = 0x4A;
    o[p++] = 0;
    o[p++] = 1;
    o[p++] = 0x10;
    if(state >= 0) {
        o[p++] = 0x10;
        o[p++] = 0x44;
        o[p++] = 0;
        o[p++] = 1;
        o[p++] = (uint8_t)state;
    }
    if(locked >= 0) {
        o[p++] = 0x10;
        o[p++] = 0x57;
        o[p++] = 0;
        o[p++] = 1;
        o[p++] = (uint8_t)locked;
    }
    fr_ie(f, 221, o, p);
}

/* Feed from an exact-size heap copy so ASan sees any over-read. */
static bool feed(PmfEngine* e, const uint8_t* bytes, size_t n, int8_t rssi, uint8_t ch, bool data) {
    uint8_t* copy = malloc(n ? n : 1);
    if(n) memcpy(copy, bytes, n);
    bool added = pmf_engine_feed(e, copy, n, rssi, ch, data);
    free(copy);
    return added;
}

static PmfEngine engine;

static PmfAp one(const Frame* f) {
    pmf_engine_reset(&engine);
    feed(&engine, f->b, f->n, -40, 6, false);
    PmfAp ap;
    pmf_engine_to_ap(&engine.aps[0], &ap);
    return ap;
}

static bool has(const PmfAp* ap, const char* label) {
    for(int i = 0; i < ap->finding_count; i++) {
        if(strcmp(ap->findings[i].label, label) == 0) return true;
    }
    return false;
}

static const uint8_t AKM_PSK[] = {2};
static const uint8_t AKM_SAE[] = {8};
static const uint8_t AKM_PSK_SAE[] = {2, 8};
static const uint8_t AKM_8021X[] = {1};
static const uint8_t AKM_OWE[] = {18};
#define MFPC 0x0040
#define MFPR 0x0080

static void test_wpa2_deauth_vulnerable(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "HomeNet");
    fr_rsn(&f, AKM_PSK, 1, MFPC, 0); /* capable, not required */
    PmfAp ap = one(&f);
    CHECK(strcmp(ap.ssid, "HomeNet") == 0);
    CHECK(!ap.hidden);
    CHECK(strcmp(ap.bssid, "11:22:33:44:55:66") == 0);
    CHECK(ap.enc == PmfEncWpa2);
    CHECK(ap.mfpc && !ap.mfpr);
    CHECK(has(&ap, "Deauth-vulnerable"));
    CHECK(ap.exploitable_count == 1);
    CHECK(ap.channel == 6 && ap.rssi == -40);
}

static void test_wpa3_clean(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Secure");
    fr_rsn(&f, AKM_SAE, 1, MFPC | MFPR, 1);
    PmfAp ap = one(&f);
    CHECK(ap.enc == PmfEncWpa3);
    CHECK(ap.mfpr && ap.bip);
    CHECK(pmf_is_clean(&ap));
}

static void test_transition(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Mixed");
    fr_rsn(&f, AKM_PSK_SAE, 2, MFPC | MFPR, 0);
    PmfAp ap = one(&f);
    CHECK(ap.enc == PmfEncWpa2Wpa3);
    CHECK(has(&ap, "Transition mode"));
    CHECK(ap.exploitable_count == 0);
}

static void test_open_wep_wpa(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0001); /* no privacy bit */
    fr_ssid(&f, "Cafe");
    PmfAp ap = one(&f);
    CHECK(ap.enc == PmfEncOpen && has(&ap, "Open network"));

    fr_begin(&f, BSSID_A, 0x0011); /* privacy, no RSN / WPA */
    fr_ssid(&f, "Old");
    ap = one(&f);
    CHECK(ap.enc == PmfEncWep && has(&ap, "WEP is broken"));

    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Legacy");
    const uint8_t wpa_ie[] = {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00};
    fr_ie(&f, 221, wpa_ie, sizeof(wpa_ie));
    ap = one(&f);
    CHECK(ap.enc == PmfEncWpa && has(&ap, "Outdated WPA / TKIP"));
}

static void test_ent_and_owe(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Corp");
    fr_rsn(&f, AKM_8021X, 1, 0, 0);
    PmfAp ap = one(&f);
    CHECK(ap.enc == PmfEncWpa2Ent && has(&ap, "Deauth-vulnerable"));

    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "OpenPlus");
    fr_rsn(&f, AKM_OWE, 1, MFPC | MFPR, 0);
    ap = one(&f);
    CHECK(ap.enc == PmfEncOwe && has(&ap, "Enhanced Open (OWE)"));
}

static void test_wps(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Wps");
    fr_rsn(&f, AKM_PSK, 1, MFPC | MFPR, 0);
    fr_wps(&f, 2, -1); /* configured, not locked */
    PmfAp ap = one(&f);
    CHECK(ap.wps && !ap.wps_adv && has(&ap, "WPS enabled"));

    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "WpsLocked");
    fr_rsn(&f, AKM_PSK, 1, MFPC | MFPR, 0);
    fr_wps(&f, 2, 1); /* configured but locked */
    ap = one(&f);
    CHECK(!ap.wps && ap.wps_adv);
    CHECK(has(&ap, "WPS advertised but locked or unconfigured"));

    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "WpsUnconf");
    fr_rsn(&f, AKM_PSK, 1, MFPC | MFPR, 0);
    fr_wps(&f, 1, -1); /* unconfigured */
    ap = one(&f);
    CHECK(!ap.wps && ap.wps_adv);
}

static void test_hidden_ssid(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ie(&f, 0, (const uint8_t*)"", 0); /* zero-length SSID */
    fr_rsn(&f, AKM_PSK, 1, 0, 0);
    PmfAp ap = one(&f);
    CHECK(ap.hidden && ap.ssid[0] == '\0');

    fr_begin(&f, BSSID_A, 0x0011);
    const uint8_t zeros[8] = {0};
    fr_ie(&f, 0, zeros, sizeof(zeros)); /* all-zero SSID */
    ap = one(&f);
    CHECK(ap.hidden && ap.ssid[0] == '\0');

    fr_begin(&f, BSSID_A, 0x0011);
    const uint8_t odd[] = {'a', 0x01, 'b', 0xFF};
    fr_ie(&f, 0, odd, sizeof(odd)); /* non-printable mixed in */
    ap = one(&f);
    CHECK(!ap.hidden && strcmp(ap.ssid, "a?b?") == 0);
}

static void test_clients(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Busy");
    fr_rsn(&f, AKM_PSK, 1, 0, 0);
    pmf_engine_reset(&engine);
    feed(&engine, f.b, f.n, -50, 1, false);

    uint8_t d[24];
    const uint8_t sta1[6] = {0x02, 1, 1, 1, 1, 1};
    const uint8_t sta2[6] = {0x02, 2, 2, 2, 2, 2};
    const uint8_t mcast[6] = {0x01, 0, 0x5e, 0, 0, 1};
    const uint8_t other[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};

    /* station -> AP (to_ds): addr1 = BSSID, addr2 = client */
    memset(d, 0, sizeof(d));
    d[0] = 0x08;
    d[1] = 0x01;
    memcpy(d + 4, BSSID_A, 6);
    memcpy(d + 10, sta1, 6);
    feed(&engine, d, sizeof(d), -50, 1, true);
    feed(&engine, d, sizeof(d), -50, 1, true); /* duplicate */

    /* AP -> station (from_ds): addr1 = client, addr2 = BSSID */
    d[1] = 0x02;
    memcpy(d + 4, sta2, 6);
    memcpy(d + 10, BSSID_A, 6);
    feed(&engine, d, sizeof(d), -50, 1, true);

    /* multicast destination: ignored */
    memcpy(d + 4, mcast, 6);
    feed(&engine, d, sizeof(d), -50, 1, true);

    /* data to an AP never seen in a beacon: ignored */
    d[1] = 0x01;
    memcpy(d + 4, other, 6);
    memcpy(d + 10, sta1, 6);
    feed(&engine, d, sizeof(d), -50, 1, true);

    /* WDS (to_ds + from_ds): not counted */
    d[1] = 0x03;
    memcpy(d + 4, BSSID_A, 6);
    feed(&engine, d, sizeof(d), -50, 1, true);

    PmfAp ap;
    pmf_engine_to_ap(&engine.aps[0], &ap);
    CHECK(ap.clients == 2);
    CHECK(pmf_engine_count(&engine) == 1);
}

static void test_rssi_and_new_flag(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Sig");
    pmf_engine_reset(&engine);
    CHECK(feed(&engine, f.b, f.n, -80, 3, false) == true); /* new */
    CHECK(feed(&engine, f.b, f.n, -45, 3, false) == false); /* known */
    CHECK(feed(&engine, f.b, f.n, -70, 3, false) == false);
    CHECK(engine.aps[0].rssi == -45); /* strongest kept */
}

static void test_non_beacon_and_short(void) {
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Probe");
    f.b[0] = 0x50; /* probe response: not parsed (matches original) */
    pmf_engine_reset(&engine);
    CHECK(feed(&engine, f.b, f.n, -40, 1, false) == false);
    CHECK(pmf_engine_count(&engine) == 0);

    fr_begin(&f, BSSID_A, 0x0011);
    CHECK(feed(&engine, f.b, 35, -40, 1, false) == false); /* < 36 bytes */
    CHECK(feed(&engine, f.b, 0, -40, 1, false) == false);
    CHECK(feed(&engine, f.b, 23, -40, 1, true) == false); /* short data */
    CHECK(pmf_engine_count(&engine) == 0);
}

static void test_truncated(void) {
    /* RSN IE cut short in the middle of the AKM list. */
    Frame f;
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Cut");
    uint8_t body[64];
    uint8_t n = rsn_body(body, AKM_PSK_SAE, 2, MFPR, 1);
    fr_ie(&f, 48, body, 16); /* only the first 16 bytes */
    (void)n;
    PmfAp ap = one(&f);
    CHECK(ap.enc == PmfEncWpa2); /* RSN seen, AKMs unparseable */
    CHECK(!ap.mfpr); /* caps never reached */

    /* An IE whose declared length runs past the end of the frame. */
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "Overrun");
    f.b[f.n++] = 48;
    f.b[f.n++] = 200; /* claims 200 bytes */
    f.b[f.n++] = 1; /* only 2 follow */
    f.b[f.n++] = 0;
    ap = one(&f);
    CHECK(strcmp(ap.ssid, "Overrun") == 0);
    CHECK(ap.enc == PmfEncWep); /* overrun IE skipped, privacy bit set */

    /* WPS attribute claiming more bytes than the IE holds. */
    fr_begin(&f, BSSID_A, 0x0011);
    fr_ssid(&f, "BadWps");
    const uint8_t bad_wps[] = {0x00, 0x50, 0xF2, 0x04, 0x10, 0x44, 0x00, 0x09, 0x02};
    fr_ie(&f, 221, bad_wps, sizeof(bad_wps));
    ap = one(&f);
    CHECK(!ap.wps && ap.wps_adv); /* WPS IE seen, state unread */
}

static void test_table_full(void) {
    pmf_engine_reset(&engine);
    int added = 0;
    for(int i = 0; i < PMF_MAX_APS + 10; i++) {
        uint8_t b[6] = {0x02, 0, 0, 0, (uint8_t)(i >> 8), (uint8_t)i};
        Frame f;
        fr_begin(&f, b, 0x0001);
        fr_ssid(&f, "x");
        if(feed(&engine, f.b, f.n, -60, 1, false)) added++;
    }
    CHECK(added == PMF_MAX_APS);
    CHECK(pmf_engine_count(&engine) == PMF_MAX_APS);
}

static uint32_t rng = 0x12345678u;
static uint32_t next(void) {
    rng = rng * 1664525u + 1013904223u;
    return rng;
}

static void test_fuzz(void) {
    pmf_engine_reset(&engine);
    uint8_t buf[600];
    for(int iter = 0; iter < 300000; iter++) {
        size_t n = next() % sizeof(buf);
        for(size_t i = 0; i < n; i++) buf[i] = (uint8_t)next();
        bool data = (next() & 3) == 0;
        if(!data && n > 0 && (next() & 1)) buf[0] = 0x80; /* bias to beacons */
        if(n >= 36 && (next() & 1)) {
            /* Plausible IE chain with random lengths. */
            size_t p = 36;
            while(p + 2 <= n) {
                static const uint8_t tags[] = {0, 48, 221, 1, 3};
                buf[p] = tags[next() % sizeof(tags)];
                buf[p + 1] = (uint8_t)(next() % 64);
                if(buf[p] == 221 && p + 6 <= n) {
                    buf[p + 2] = 0x00;
                    buf[p + 3] = 0x50;
                    buf[p + 4] = 0xF2;
                    buf[p + 5] = (next() & 1) ? 0x04 : 0x01;
                }
                p += 2 + buf[p + 1];
            }
        }
        feed(&engine, buf, n, (int8_t)(next() % 100 - 100), (uint8_t)(1 + next() % 13), data);
        if((iter & 4095) == 0) pmf_engine_reset(&engine);
    }
    for(int i = 0; i < PMF_MAX_APS; i++) {
        if(!engine.aps[i].used) continue;
        PmfAp ap;
        pmf_engine_to_ap(&engine.aps[i], &ap);
        CHECK(ap.finding_count <= PMF_MAX_FINDINGS);
        CHECK(strlen(ap.ssid) <= PMF_MAX_SSID_LEN);
        CHECK(strlen(ap.bssid) == 17);
    }
}

int main(void) {
    test_wpa2_deauth_vulnerable();
    test_wpa3_clean();
    test_transition();
    test_open_wep_wpa();
    test_ent_and_owe();
    test_wps();
    test_hidden_ssid();
    test_clients();
    test_rssi_and_new_flag();
    test_non_beacon_and_short();
    test_truncated();
    test_table_full();
    test_fuzz();
    if(failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("boot_sniffer engine: all checks passed\n");
    return 0;
}
