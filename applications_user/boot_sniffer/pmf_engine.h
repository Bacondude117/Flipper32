/*
 * pmf_engine.h - on-device beacon parser for Boot Sniffer.
 *
 * Adapted from the Boot Sniffer 2.4 devboard firmware (pmf_audit.c),
 * Copyright (c) 2026 Anthony Lee, MIT License (see LICENSE). The
 * original ran on a separate ESP32-S2 and sent results over UART; here
 * the ESP32-S3 parses its own promiscuous frames, so the UART protocol
 * is gone and results go straight into PmfAp.
 *
 * Pure C: no Furi / FreeRTOS includes, so it is unit tested on a host
 * with real beacon bytes. Not thread-safe on its own: the caller keeps
 * a single writer (the radio callback) and reads only after it drains.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pmf_logic.h"

#define PMF_ENGINE_MAX_CLIENTS 8

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[PMF_MAX_SSID_LEN];
    uint8_t ssid_len; /* 0 = hidden */
    uint8_t channel;
    int8_t rssi; /* strongest seen */
    bool privacy; /* capability "privacy" bit (WEP/WPA) */
    bool has_rsn; /* RSN IE (tag 48) seen */
    bool has_wpa; /* WPA vendor IE seen */
    bool akm_psk;
    bool akm_sae;
    bool akm_ent; /* 802.1X AKM */
    bool akm_owe;
    bool mfpc;
    bool mfpr;
    bool bip; /* group mgmt cipher = BIP (type 6) */
    bool wps; /* WPS vendor IE present */
    bool wps_configured; /* WPS State 0x1044 == Configured (2) */
    bool wps_locked; /* AP Setup Locked 0x1057 == 1 */
    uint8_t clients[PMF_ENGINE_MAX_CLIENTS][6];
    uint8_t client_count;
    bool used;
} PmfEngineAp;

typedef struct {
    PmfEngineAp aps[PMF_MAX_APS];
} PmfEngine;

/* Clear every AP. */
void pmf_engine_reset(PmfEngine* engine);

/* Feed one 802.11 frame. `frame` excludes the 4-byte FCS. Management
 * frames are parsed only when they are beacons; data frames add a
 * client to an AP already seen. Returns true when a new AP was added. */
bool pmf_engine_feed(
    PmfEngine* engine,
    const uint8_t* frame,
    size_t len,
    int8_t rssi,
    uint8_t channel,
    bool is_data);

/* Number of APs in the table. */
size_t pmf_engine_count(const PmfEngine* engine);

/* Classify encryption from parsed beacon facts only. */
PmfEnc pmf_engine_encryption(const PmfEngineAp* ap);

/* Convert one AP into the display struct and compute its findings. */
void pmf_engine_to_ap(const PmfEngineAp* src, PmfAp* dst);
