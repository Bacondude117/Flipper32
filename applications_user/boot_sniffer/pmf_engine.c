/*
 * pmf_engine.c - on-device beacon parser for Boot Sniffer.
 *
 * Adapted from the Boot Sniffer 2.4 devboard firmware (pmf_audit.c),
 * Copyright (c) 2026 Anthony Lee, MIT License (see LICENSE). The RSN,
 * WPS and IE parsers below are his, unchanged except for naming and the
 * removal of the FreeRTOS mutex (see pmf_engine.h).
 *
 * Facts read straight from beacon frames:
 *   - SSID, BSSID, channel, RSSI
 *   - PMF flags from the RSN IE (tag 48) Capabilities field:
 *       MFPC = bit 6 (0x40), MFPR = bit 7 (0x80), IEEE 802.11-2020 9.4.2.24
 *   - BIP group management cipher (type 6)
 *   - WPS vendor IE (OUI 00:50:F2 type 4) and its State / Locked attributes
 *   - distinct client MACs sending data frames to a known AP
 */
#include "pmf_engine.h"

#include <stdio.h>
#include <string.h>

static bool mac_eq(const uint8_t* a, const uint8_t* b) {
    return memcmp(a, b, 6) == 0;
}

static PmfEngineAp* find_ap(PmfEngine* e, const uint8_t* bssid) {
    for(int i = 0; i < PMF_MAX_APS; i++) {
        if(e->aps[i].used && mac_eq(e->aps[i].bssid, bssid)) return &e->aps[i];
    }
    return NULL;
}

/* Returns the AP and sets *added when a new slot was taken. NULL when the
 * table is full: the AP is dropped, as in the original. */
static PmfEngineAp* find_or_add_ap(PmfEngine* e, const uint8_t* bssid, bool* added) {
    PmfEngineAp* ap = find_ap(e, bssid);
    if(ap) return ap;
    for(int i = 0; i < PMF_MAX_APS; i++) {
        if(!e->aps[i].used) {
            memset(&e->aps[i], 0, sizeof(PmfEngineAp));
            memcpy(e->aps[i].bssid, bssid, 6);
            e->aps[i].rssi = -127;
            e->aps[i].used = true;
            *added = true;
            return &e->aps[i];
        }
    }
    return NULL;
}

static void add_client(PmfEngineAp* ap, const uint8_t* mac) {
    if(mac[0] & 0x01) return; /* ignore multicast/broadcast */
    for(int i = 0; i < ap->client_count; i++) {
        if(mac_eq(ap->clients[i], mac)) return;
    }
    if(ap->client_count < PMF_ENGINE_MAX_CLIENTS) {
        memcpy(ap->clients[ap->client_count], mac, 6);
        ap->client_count++;
    }
}

/*
 * One RSN IE body (bytes after tag+length).
 * Layout: version(2) | group cipher(4) | pairwise count(2) | pairwise
 * list(4 each) | AKM count(2) | AKM list(4 each) | RSN caps(2) |
 * [PMKID count(2) | PMKID list(16 each) | group mgmt cipher(4)].
 * Little-endian. Every step is bounds checked (p <= len always holds),
 * so a truncated IE yields what could be parsed.
 */
static void parse_rsn_ie(const uint8_t* ie, size_t len, PmfEngineAp* ap) {
    size_t p = 0;
    ap->has_rsn = true;
    if(len < 2) return;
    p += 2; /* version */

    if(len - p < 4) return;
    p += 4; /* group cipher suite */

    if(len - p < 2) return;
    uint16_t pairwise_count = ie[p] | (ie[p + 1] << 8);
    p += 2;
    if(len - p < (size_t)pairwise_count * 4) return;
    p += (size_t)pairwise_count * 4;

    if(len - p < 2) return;
    uint16_t akm_count = ie[p] | (ie[p + 1] << 8);
    p += 2;
    if(len - p < (size_t)akm_count * 4) return;
    for(int i = 0; i < akm_count; i++) {
        const uint8_t* akm = ie + p + (size_t)i * 4;
        /* AKM suite OUI 00:0F:AC + type (IEEE 802.11-2020 Table 9-151). */
        if(akm[0] == 0x00 && akm[1] == 0x0F && akm[2] == 0xAC) {
            switch(akm[3]) {
            case 1:
            case 3:
            case 5: /* 802.1X family */
            case 11:
            case 12:
            case 13: /* Suite-B / CNSA / FT 802.1X SHA-384 */
            case 14:
            case 15:
            case 16:
            case 17: /* FILS (802.1X) */
            case 22:
            case 23: /* 802.1X SHA-384 / FT 802.1X SHA-384 */
                ap->akm_ent = true;
                break;
            case 2:
            case 4:
            case 6: /* PSK family (6 = PSK-SHA256) */
            case 19:
            case 20: /* FT-PSK / PSK SHA-384 */
                ap->akm_psk = true;
                break;
            case 8:
            case 9: /* SAE family */
            case 24:
            case 25: /* SAE EXT KEY / FT SAE EXT KEY */
                ap->akm_sae = true;
                break;
            case 18: /* OWE */
                ap->akm_owe = true;
                break;
            default:
                /* TDLS, AP-PEER-KEY, PASN: not an infrastructure AKM. */
                break;
            }
        }
    }
    p += (size_t)akm_count * 4;

    if(len - p < 2) return;
    /* RSN Capabilities, little-endian: MFPC = bit 6, MFPR = bit 7. */
    uint16_t rsn_caps = ie[p] | (ie[p + 1] << 8);
    ap->mfpc = (rsn_caps & 0x0040) != 0;
    ap->mfpr = (rsn_caps & 0x0080) != 0;
    p += 2;

    /* Optional PMKID count + list, then group management cipher suite. */
    if(len - p < 2) return;
    uint16_t pmkid_count = ie[p] | (ie[p + 1] << 8);
    p += 2;
    if(len - p < (size_t)pmkid_count * 16) return;
    p += (size_t)pmkid_count * 16;
    if(len - p >= 4) {
        const uint8_t* gmc = ie + p;
        if(gmc[0] == 0x00 && gmc[1] == 0x0F && gmc[2] == 0xAC && gmc[3] == 6) {
            ap->bip = true; /* BIP (128) */
        }
    }
}

/* WPS vendor IE attributes (after the 4-byte OUI+type). TLV: Type(2,BE) |
 * Length(2,BE) | Value. Only State 0x1044 and AP Setup Locked 0x1057. */
static void parse_wps_ie(const uint8_t* tlv, size_t len, PmfEngineAp* ap) {
    size_t p = 0;
    while(p + 4 <= len) {
        uint16_t type = (uint16_t)((tlv[p] << 8) | tlv[p + 1]);
        uint16_t alen = (uint16_t)((tlv[p + 2] << 8) | tlv[p + 3]);
        if(p + 4 + alen > len) break; /* truncated attribute: stop */
        const uint8_t* val = tlv + p + 4;
        if(type == 0x1044 && alen >= 1) {
            ap->wps_configured = (val[0] == 2);
        } else if(type == 0x1057 && alen >= 1) {
            ap->wps_locked = (val[0] == 1);
        }
        p += 4 + alen;
    }
}

/* Walk the tagged IEs of a beacon body. */
static void parse_beacon_ies(const uint8_t* ies, size_t len, PmfEngineAp* ap) {
    size_t p = 0;
    while(p + 2 <= len) {
        uint8_t tag = ies[p];
        uint8_t ilen = ies[p + 1];
        if(p + 2 + ilen > len) break; /* truncated IE: stop */
        const uint8_t* body = ies + p + 2;
        switch(tag) {
        case 0: /* SSID */
            if(ilen <= PMF_MAX_SSID_LEN) {
                memcpy(ap->ssid, body, ilen);
                ap->ssid_len = ilen;
            }
            break;
        case 48: /* RSN */
            parse_rsn_ie(body, ilen, ap);
            break;
        case 221: /* vendor-specific */
            if(ilen >= 4 && body[0] == 0x00 && body[1] == 0x50 && body[2] == 0xF2) {
                if(body[3] == 0x01) ap->has_wpa = true; /* WPA IE */
                if(body[3] == 0x04) { /* WPS IE */
                    ap->wps = true;
                    parse_wps_ie(body + 4, ilen - 4, ap);
                }
            }
            break;
        default:
            break;
        }
        p += 2 + ilen;
    }
}

static bool handle_beacon(
    PmfEngine* e,
    const uint8_t* payload,
    size_t len,
    int8_t rssi,
    uint8_t channel) {
    /* 24-byte MAC header + 12 fixed bytes (timestamp 8, interval 2,
     * capability 2). Capability "privacy" bit is 0x0010. */
    if(len < 36) return false;
    uint16_t cap = payload[34] | (payload[35] << 8);
    bool added = false;
    PmfEngineAp* ap = find_or_add_ap(e, payload + 10, &added); /* addr2 = BSSID */
    if(ap) {
        ap->channel = channel;
        if(rssi > ap->rssi) ap->rssi = rssi;
        ap->privacy = (cap & 0x0010) != 0;
        parse_beacon_ies(payload + 36, len - 36, ap);
    }
    return added;
}

static void handle_data_frame(PmfEngine* e, const uint8_t* payload, size_t len) {
    if(len < 24) return;
    uint8_t fc1 = payload[1];
    bool to_ds = (fc1 & 0x01) != 0;
    bool from_ds = (fc1 & 0x02) != 0;
    const uint8_t* bssid;
    const uint8_t* client;

    if(!to_ds && from_ds) { /* AP -> station */
        bssid = payload + 10; /* addr2 */
        client = payload + 4; /* addr1 */
    } else if(to_ds && !from_ds) { /* station -> AP */
        bssid = payload + 4; /* addr1 */
        client = payload + 10; /* addr2 */
    } else {
        return; /* WDS / IBSS: not counted */
    }

    PmfEngineAp* ap = find_ap(e, bssid); /* only clients of known APs */
    if(ap) add_client(ap, client);
}

void pmf_engine_reset(PmfEngine* engine) {
    memset(engine, 0, sizeof(PmfEngine));
    for(int i = 0; i < PMF_MAX_APS; i++) engine->aps[i].rssi = -127;
}

bool pmf_engine_feed(
    PmfEngine* engine,
    const uint8_t* frame,
    size_t len,
    int8_t rssi,
    uint8_t channel,
    bool is_data) {
    if(frame == NULL || len < 1) return false;
    if(is_data) {
        handle_data_frame(engine, frame, len);
        return false;
    }
    if(frame[0] == 0x80) return handle_beacon(engine, frame, len, rssi, channel);
    return false;
}

size_t pmf_engine_count(const PmfEngine* engine) {
    size_t n = 0;
    for(int i = 0; i < PMF_MAX_APS; i++) {
        if(engine->aps[i].used) n++;
    }
    return n;
}

PmfEnc pmf_engine_encryption(const PmfEngineAp* ap) {
    if(ap->has_rsn) {
        if(ap->akm_owe && !ap->akm_psk && !ap->akm_sae && !ap->akm_ent) return PmfEncOwe;
        if(ap->akm_sae && ap->akm_psk) return PmfEncWpa2Wpa3;
        if(ap->akm_sae && ap->akm_ent) return PmfEncWpa3Ent;
        if(ap->akm_sae) return PmfEncWpa3;
        if(ap->akm_ent) return PmfEncWpa2Ent;
        if(ap->akm_psk) return PmfEncWpa2;
        return PmfEncWpa2; /* RSN present but AKM list unparseable */
    }
    if(ap->has_wpa) return PmfEncWpa;
    if(ap->privacy) return PmfEncWep;
    return PmfEncOpen;
}

void pmf_engine_to_ap(const PmfEngineAp* src, PmfAp* dst) {
    memset(dst, 0, sizeof(PmfAp));

    snprintf(
        dst->bssid,
        sizeof(dst->bssid),
        "%02x:%02x:%02x:%02x:%02x:%02x",
        src->bssid[0],
        src->bssid[1],
        src->bssid[2],
        src->bssid[3],
        src->bssid[4],
        src->bssid[5]);

    /* SSID: printable ASCII only, as the original's decoder did. An empty
     * or all-zero SSID (a common way to hide a network) is shown as hidden
     * so the BSSID is displayed instead of a row of '?'. */
    bool any_nonzero = false;
    size_t n = src->ssid_len;
    if(n > PMF_MAX_SSID_LEN) n = PMF_MAX_SSID_LEN;
    for(size_t i = 0; i < n; i++) {
        uint8_t c = src->ssid[i];
        if(c != 0) any_nonzero = true;
        dst->ssid[i] = (c < 0x20 || c >= 0x7F) ? '?' : (char)c;
    }
    dst->ssid[n] = '\0';
    if(n == 0 || !any_nonzero) {
        dst->hidden = true;
        dst->ssid[0] = '\0';
    }

    dst->channel = src->channel;
    dst->rssi = src->rssi;
    dst->enc = pmf_engine_encryption(src);
    strncpy(dst->enc_str, pmf_enc_to_str(dst->enc), sizeof(dst->enc_str) - 1);
    dst->mfpc = src->mfpc;
    dst->mfpr = src->mfpr;
    dst->bip = src->bip;

    /* wps = Configured AND not locked (PIN usable); wps_adv = advertised
     * but locked or unconfigured. Mutually exclusive. */
    bool wps_live = src->wps && src->wps_configured && !src->wps_locked;
    dst->wps = wps_live;
    dst->wps_adv = src->wps && !wps_live;
    dst->clients = src->client_count;

    pmf_compute_findings(dst);
}
