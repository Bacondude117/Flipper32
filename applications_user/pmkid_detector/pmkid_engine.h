/*
 * pmkid_engine.h - on-device 802.11 parser for the PMKID / deauth detector.
 *
 * Pure C (no Furi / FreeRTOS), so it is unit tested on a host with real
 * frame bytes. Not thread-safe on its own: the caller keeps a single
 * writer (the radio callback) and reads only after it drains.
 *
 * It watches promiscuous management and data frames and records, per AP:
 *   - the SSID and channel (from beacons / probe responses),
 *   - whether a WPA2 PMKID was seen in an EAPOL-Key message 1 (the value
 *     a hashcat 22000 attack needs), and the PMKID bytes,
 *   - how many deauthentication / disassociation frames name the AP
 *     (a deauth flood, used to force a handshake or as a DoS).
 *
 * Detection only: it never transmits.
 *
 * Copyright (c) 2026 Flipper32 contributors. MIT License (see LICENSE).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PMKID_MAX_APS 64
#define PMKID_MAX_SSID_LEN 32
#define PMKID_LEN 16

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[PMKID_MAX_SSID_LEN];
    uint8_t ssid_len; /* 0 = hidden / not seen yet */
    uint8_t channel;
    int8_t rssi; /* strongest seen */
    bool has_pmkid;
    uint8_t pmkid[PMKID_LEN];
    uint32_t deauth_count;
    uint32_t disassoc_count;
    bool used;
} PmkidAp;

typedef struct {
    PmkidAp aps[PMKID_MAX_APS];
} PmkidEngine;

/* Clear every AP. */
void pmkid_engine_reset(PmkidEngine* engine);

/* Feed one 802.11 frame, FCS already removed. Returns true when a new AP
 * record is created (so the caller can bump a "found" counter). */
bool pmkid_engine_feed(
    PmkidEngine* engine,
    const uint8_t* frame,
    size_t len,
    int8_t rssi,
    uint8_t channel,
    bool is_data);

/* Number of AP records. */
size_t pmkid_engine_count(const PmkidEngine* engine);

/* Count of APs that yielded a PMKID. */
size_t pmkid_engine_pmkid_count(const PmkidEngine* engine);
