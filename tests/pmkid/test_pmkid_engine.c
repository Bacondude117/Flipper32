/*
 * Host unit + fuzz test for the PMKID / deauth detector engine.
 * Built with ASan/UBSan by tests/pmkid/run.py.
 */
#include "pmkid_engine.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t BSSID[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
static const uint8_t STA[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

/* Build a beacon with a given SSID. Returns length. buf must be >= 64. */
static size_t make_beacon(uint8_t* b, const char* ssid) {
    size_t n = 0;
    b[n++] = 0x80; /* FC: mgmt, beacon */
    b[n++] = 0x00; /* FC flags */
    b[n++] = 0;
    b[n++] = 0; /* duration */
    memcpy(b + n, STA, 6);
    n += 6; /* addr1 (dest, broadcast-ish) */
    memcpy(b + n, BSSID, 6);
    n += 6; /* addr2 */
    memcpy(b + n, BSSID, 6);
    n += 6; /* addr3 = BSSID */
    b[n++] = 0;
    b[n++] = 0; /* seq */
    memset(b + n, 0, 12);
    n += 12; /* timestamp+interval+caps */
    b[n++] = 0; /* SSID tag id */
    size_t sl = strlen(ssid);
    b[n++] = (uint8_t)sl;
    memcpy(b + n, ssid, sl);
    n += sl;
    return n;
}

static size_t make_deauth(uint8_t* b) {
    size_t n = 0;
    b[n++] = 0xC0; /* FC: mgmt, deauth (subtype 12) */
    b[n++] = 0x00;
    b[n++] = 0;
    b[n++] = 0;
    memcpy(b + n, STA, 6);
    n += 6;
    memcpy(b + n, BSSID, 6);
    n += 6;
    memcpy(b + n, BSSID, 6);
    n += 6; /* addr3 = BSSID */
    b[n++] = 0;
    b[n++] = 0;
    b[n++] = 0x01;
    b[n++] = 0x00; /* reason code */
    return n;
}

/* EAPOL-Key M1 (AP->STA) carrying a PMKID KDE. */
static size_t make_eapol_m1_pmkid(uint8_t* b, const uint8_t pmkid[16], int include_pmkid) {
    size_t n = 0;
    b[n++] = 0x08; /* FC: data, subtype 0 (non-QoS) */
    b[n++] = 0x02; /* FromDS set (AP->STA) */
    b[n++] = 0;
    b[n++] = 0;
    memcpy(b + n, STA, 6);
    n += 6; /* addr1 = dest STA */
    memcpy(b + n, BSSID, 6);
    n += 6; /* addr2 = BSSID */
    memcpy(b + n, BSSID, 6);
    n += 6; /* addr3 */
    b[n++] = 0;
    b[n++] = 0; /* seq */
    /* LLC/SNAP + EAPOL ethertype */
    static const uint8_t snap[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E};
    memcpy(b + n, snap, 8);
    n += 8;
    /* 802.1X header */
    b[n++] = 0x02; /* version */
    b[n++] = 0x03; /* type = EAPOL-Key */
    size_t x1x_len_off = n;
    b[n++] = 0;
    b[n++] = 0; /* length placeholder */
    size_t body = n;
    b[n++] = 0x02; /* descriptor type RSN */
    b[n++] = 0x00;
    b[n++] = 0x8a; /* key_info: Pairwise(0x08)+ACK(0x80)+ver = 0x008a, MIC/Install clear */
    b[n++] = 0x00;
    b[n++] = 0x10; /* key length */
    memset(b + n, 0, 8);
    n += 8; /* replay */
    memset(b + n, 0xAB, 32);
    n += 32; /* nonce */
    memset(b + n, 0, 16);
    n += 16; /* iv */
    memset(b + n, 0, 8);
    n += 8; /* rsc */
    memset(b + n, 0, 8);
    n += 8; /* id */
    memset(b + n, 0, 16);
    n += 16; /* mic */
    size_t kdl_off = n;
    b[n++] = 0;
    b[n++] = 0; /* key_data_len placeholder */
    size_t kd_start = n;
    if(include_pmkid) {
        b[n++] = 0xDD; /* KDE */
        b[n++] = 0x14; /* len = 4 + 16 */
        b[n++] = 0x00;
        b[n++] = 0x0F;
        b[n++] = 0xAC; /* RSN OUI */
        b[n++] = 0x04; /* data type = PMKID */
        memcpy(b + n, pmkid, 16);
        n += 16;
    }
    uint16_t kd_len = (uint16_t)(n - kd_start);
    b[kdl_off] = (uint8_t)(kd_len >> 8);
    b[kdl_off + 1] = (uint8_t)(kd_len & 0xFF);
    uint16_t x1x_len = (uint16_t)(n - body);
    b[x1x_len_off] = (uint8_t)(x1x_len >> 8);
    b[x1x_len_off + 1] = (uint8_t)(x1x_len & 0xFF);
    return n;
}

int main(void) {
    PmkidEngine* e = calloc(1, sizeof(PmkidEngine));
    assert(e);
    uint8_t buf[256];

    /* Beacon: one AP with SSID. */
    pmkid_engine_reset(e);
    size_t bl = make_beacon(buf, "TestNet");
    assert(pmkid_engine_feed(e, buf, bl, -40, 6, false) == true);
    assert(pmkid_engine_feed(e, buf, bl, -40, 6, false) == false); /* same AP again */
    assert(pmkid_engine_count(e) == 1);
    assert(e->aps[0].ssid_len == 7 && memcmp(e->aps[0].ssid, "TestNet", 7) == 0);
    assert(e->aps[0].channel == 6);

    /* Deauth frames counted on the AP. */
    size_t dl = make_deauth(buf);
    pmkid_engine_feed(e, buf, dl, -50, 6, false);
    pmkid_engine_feed(e, buf, dl, -50, 6, false);
    assert(e->aps[0].deauth_count == 2);
    assert(pmkid_engine_count(e) == 1); /* no new AP */

    /* EAPOL M1 with PMKID. */
    uint8_t want[16];
    for(int i = 0; i < 16; i++) want[i] = (uint8_t)(0x10 + i);
    size_t el = make_eapol_m1_pmkid(buf, want, 1);
    pmkid_engine_feed(e, buf, el, -45, 6, true);
    assert(e->aps[0].has_pmkid == true);
    assert(memcmp(e->aps[0].pmkid, want, 16) == 0);
    assert(pmkid_engine_pmkid_count(e) == 1);

    /* EAPOL M1 without a PMKID KDE: no PMKID recorded for a fresh AP. */
    pmkid_engine_reset(e);
    el = make_eapol_m1_pmkid(buf, want, 0);
    pmkid_engine_feed(e, buf, el, -45, 6, true);
    assert(pmkid_engine_pmkid_count(e) == 0);

    /* Truncation: every prefix of each frame must be safe and not crash. */
    pmkid_engine_reset(e);
    size_t full = make_eapol_m1_pmkid(buf, want, 1);
    for(size_t n = 0; n <= full; n++) pmkid_engine_feed(e, buf, n, -45, 6, true);
    full = make_beacon(buf, "Trunc");
    for(size_t n = 0; n <= full; n++) pmkid_engine_feed(e, buf, n, -45, 6, false);

    /* Fuzz: random bytes, both types, never read out of bounds. */
    srand(1234);
    for(int iter = 0; iter < 200000; iter++) {
        size_t n = (size_t)(rand() % (int)sizeof(buf));
        for(size_t i = 0; i < n; i++) buf[i] = (uint8_t)rand();
        pmkid_engine_feed(e, buf, n, (int8_t)rand(), (uint8_t)(rand() % 14), rand() & 1);
    }

    /* Table-full: feed many distinct beacons, must not overflow. */
    pmkid_engine_reset(e);
    for(int i = 0; i < PMKID_MAX_APS + 20; i++) {
        bl = make_beacon(buf, "N");
        buf[16] = buf[10] = (uint8_t)(i + 1); /* vary BSSID first byte (addr2/addr3) */
        pmkid_engine_feed(e, buf, bl, -40, 1, false);
    }
    assert(pmkid_engine_count(e) <= PMKID_MAX_APS);

    free(e);
    printf("pmkid_engine: all tests passed\n");
    return 0;
}
