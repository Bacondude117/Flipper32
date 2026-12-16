/*
 * pmkid_engine.c - see pmkid_engine.h.
 *
 * Every read of the frame is bounds-checked against len before it
 * happens; the host fuzz test feeds truncated and malformed frames to
 * prove the parser never reads past the buffer.
 */
#include "pmkid_engine.h"

#include <string.h>

/* ---- 802.11 frame-control helpers ---- */
#define FC_TYPE(fc0) (((fc0) >> 2) & 0x3)
#define FC_SUBTYPE(fc0) (((fc0) >> 4) & 0xF)
#define FC_TYPE_MGMT 0
#define FC_TYPE_DATA 2
#define FC_SUB_PROBE_RESP 5
#define FC_SUB_BEACON 8
#define FC_SUB_DISASSOC 10
#define FC_SUB_DEAUTH 12
#define FC_DATA_QOS_BIT 0x80 /* subtype bit that marks QoS data */

/* fc1 (second frame-control byte) flags */
#define FC1_TO_DS 0x01
#define FC1_FROM_DS 0x02

#define WLAN_MGMT_HDR 24 /* FC2 + dur2 + addr1/2/3 (18) + seq2 */
#define WLAN_FIXED_BEACON 12 /* timestamp8 + interval2 + caps2 */

static PmkidAp* find_ap(PmkidEngine* e, const uint8_t* bssid) {
    for(size_t i = 0; i < PMKID_MAX_APS; i++) {
        if(e->aps[i].used && memcmp(e->aps[i].bssid, bssid, 6) == 0) return &e->aps[i];
    }
    return NULL;
}

/* Find the AP record for this BSSID, creating it if room remains.
 * *created is set true when a new record is allocated. */
static PmkidAp* get_ap(PmkidEngine* e, const uint8_t* bssid, bool* created) {
    *created = false;
    PmkidAp* ap = find_ap(e, bssid);
    if(ap) return ap;
    for(size_t i = 0; i < PMKID_MAX_APS; i++) {
        if(!e->aps[i].used) {
            ap = &e->aps[i];
            memset(ap, 0, sizeof(*ap));
            memcpy(ap->bssid, bssid, 6);
            ap->used = true;
            ap->rssi = -128;
            *created = true;
            return ap;
        }
    }
    return NULL; /* table full */
}

/* A BSSID of all-zero or all-broadcast is not a real AP. */
static bool bssid_valid(const uint8_t* b) {
    uint8_t a = 0, f = 0xFF;
    for(int i = 0; i < 6; i++) {
        a |= b[i];
        f &= b[i];
    }
    return a != 0 && f != 0xFF;
}

static void note_rssi(PmkidAp* ap, int8_t rssi, uint8_t channel) {
    if(rssi > ap->rssi) ap->rssi = rssi;
    if(channel) ap->channel = channel;
}

/* Parse the SSID element from a beacon / probe-response body. */
static void parse_ssid(PmkidAp* ap, const uint8_t* frame, size_t len) {
    size_t pos = WLAN_MGMT_HDR + WLAN_FIXED_BEACON;
    /* Tagged parameters: id(1) len(1) data(len). We only want tag 0. */
    while(pos + 2 <= len) {
        uint8_t id = frame[pos];
        uint8_t ilen = frame[pos + 1];
        if(pos + 2 + ilen > len) break;
        if(id == 0) { /* SSID */
            uint8_t n = ilen;
            if(n > PMKID_MAX_SSID_LEN) n = PMKID_MAX_SSID_LEN;
            /* An all-zero SSID of any length is a hidden network. */
            bool hidden = true;
            for(uint8_t i = 0; i < n; i++) {
                if(frame[pos + 2 + i] != 0) {
                    hidden = false;
                    break;
                }
            }
            if(!hidden) {
                memcpy(ap->ssid, frame + pos + 2, n);
                ap->ssid_len = n;
            }
            return;
        }
        pos += 2 + ilen;
    }
}

/* Scan EAPOL key-data for the RSN PMKID KDE and copy it out.
 * KDE: 0xDD len(1) 00-0F-AC(3) type(1)=4 pmkid(16). Returns true on hit. */
static bool find_pmkid_kde(const uint8_t* kd, size_t kd_len, uint8_t out[PMKID_LEN]) {
    static const uint8_t rsn_oui[3] = {0x00, 0x0F, 0xAC};
    size_t pos = 0;
    while(pos + 2 <= kd_len) {
        uint8_t id = kd[pos];
        uint8_t ilen = kd[pos + 1];
        if(pos + 2 + ilen > kd_len) break;
        if(id == 0xDD && ilen >= 4 + PMKID_LEN && memcmp(kd + pos + 2, rsn_oui, 3) == 0 &&
           kd[pos + 2 + 3] == 0x04) {
            memcpy(out, kd + pos + 2 + 4, PMKID_LEN);
            return true;
        }
        pos += 2 + ilen;
    }
    return false;
}

/* Handle a data frame: look for EAPOL-Key M1 carrying a PMKID. */
static void parse_data(PmkidEngine* e, const uint8_t* frame, size_t len, bool* created) {
    if(len < WLAN_MGMT_HDR) return;
    uint8_t fc0 = frame[0];
    uint8_t fc1 = frame[1];
    size_t hdr = WLAN_MGMT_HDR;
    if(FC_SUBTYPE(fc0) & (FC_DATA_QOS_BIT >> 4)) hdr += 2; /* QoS control */
    /* 4-address frames (WDS) add a 4th address; rare, and never carries the
     * AP->STA EAPOL we want, so skip them. */
    if((fc1 & (FC1_TO_DS | FC1_FROM_DS)) == (FC1_TO_DS | FC1_FROM_DS)) return;

    /* BSSID: for an AP->STA data frame (FromDS set) it is address 2. */
    const uint8_t* bssid = frame + 10; /* addr2 */
    if(!bssid_valid(bssid)) return;

    /* LLC/SNAP + EtherType 0x888E (EAPOL). */
    static const uint8_t snap_eapol[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E};
    if(hdr + 8 > len || memcmp(frame + hdr, snap_eapol, 8) != 0) return;
    size_t pos = hdr + 8;

    /* 802.1X header: version(1) type(1) length(2). type 3 = EAPOL-Key. */
    if(pos + 4 > len) return;
    if(frame[pos + 1] != 3) return;
    pos += 4;

    /* EAPOL-Key body: desc(1) key_info(2) key_len(2) replay(8) nonce(32)
     * iv(16) rsc(8) id(8) mic(16) key_data_len(2) key_data[]. */
    if(pos + 1 + 2 > len) return;
    uint16_t key_info = (uint16_t)((frame[pos + 1] << 8) | frame[pos + 2]);
    /* M1 of the 4-way handshake: Pairwise + ACK set, MIC / Install clear. */
    const uint16_t KI_PAIRWISE = 0x0008, KI_INSTALL = 0x0040, KI_ACK = 0x0080, KI_MIC = 0x0100;
    bool is_m1 = (key_info & KI_PAIRWISE) && (key_info & KI_ACK) &&
                 !(key_info & KI_MIC) && !(key_info & KI_INSTALL);
    if(!is_m1) return;

    size_t kdl_off = pos + 1 + 2 + 2 + 8 + 32 + 16 + 8 + 8 + 16; /* to key_data_len */
    if(kdl_off + 2 > len) return;
    uint16_t kd_len = (uint16_t)((frame[kdl_off] << 8) | frame[kdl_off + 1]);
    size_t kd_off = kdl_off + 2;
    if(kd_off + kd_len > len) kd_len = (uint16_t)(len - kd_off); /* clamp */

    uint8_t pmkid[PMKID_LEN];
    if(!find_pmkid_kde(frame + kd_off, kd_len, pmkid)) return;

    PmkidAp* ap = get_ap(e, bssid, created);
    if(!ap) return;
    if(!ap->has_pmkid) {
        ap->has_pmkid = true;
        memcpy(ap->pmkid, pmkid, PMKID_LEN);
    }
}

void pmkid_engine_reset(PmkidEngine* e) {
    memset(e, 0, sizeof(*e));
}

bool pmkid_engine_feed(
    PmkidEngine* e,
    const uint8_t* frame,
    size_t len,
    int8_t rssi,
    uint8_t channel,
    bool is_data) {
    if(len < 2) return false;
    bool created = false;

    if(is_data) {
        parse_data(e, frame, len, &created);
        return created;
    }

    /* Management frame. Needs the full 24-byte header for addr3 (BSSID). */
    if(len < WLAN_MGMT_HDR) return false;
    uint8_t sub = FC_SUBTYPE(frame[0]);
    const uint8_t* bssid = frame + 16; /* addr3 */
    if(!bssid_valid(bssid)) return false;

    if(sub == FC_SUB_BEACON || sub == FC_SUB_PROBE_RESP) {
        PmkidAp* ap = get_ap(e, bssid, &created);
        if(!ap) return false;
        note_rssi(ap, rssi, channel);
        parse_ssid(ap, frame, len);
    } else if(sub == FC_SUB_DEAUTH || sub == FC_SUB_DISASSOC) {
        PmkidAp* ap = get_ap(e, bssid, &created);
        if(!ap) return false;
        note_rssi(ap, rssi, channel);
        if(sub == FC_SUB_DEAUTH)
            ap->deauth_count++;
        else
            ap->disassoc_count++;
    }
    return created;
}

size_t pmkid_engine_count(const PmkidEngine* e) {
    size_t n = 0;
    for(size_t i = 0; i < PMKID_MAX_APS; i++)
        if(e->aps[i].used) n++;
    return n;
}

size_t pmkid_engine_pmkid_count(const PmkidEngine* e) {
    size_t n = 0;
    for(size_t i = 0; i < PMKID_MAX_APS; i++)
        if(e->aps[i].used && e->aps[i].has_pmkid) n++;
    return n;
}
