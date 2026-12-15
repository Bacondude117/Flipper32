/*
 * pmf_radio.c - drives the ESP32-S3's own Wi-Fi radio for Boot Sniffer.
 *
 * Same lease/drain pattern as the wardriver survey: the radio callback
 * only runs while `owner` is set, stop clears `owner`, turns promiscuous
 * mode off and waits for in-flight callbacks before the lease ends.
 */
#include "pmf_radio.h"

#include <furi.h>
#include <wifi/wlan_hal.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 2.4 GHz channels 1-13; 14 is Japan 802.11b only and skipped. */
#define PMF_FIRST_CHANNEL_DEFAULT 1
#define PMF_CHANNEL_COUNT_DEFAULT 11
#define PMF_LAST_CHANNEL_MAX 13

struct PmfRadio {
    /* This struct is in internal RAM: `callbacks` and `found` are
     * read-modify-written atomically, and ESP32-S3 atomics must not
     * target PSRAM, where FAP .bss lives. */
    uint32_t callbacks; /* radio callbacks currently running */
    uint32_t found; /* APs added to the engine */
    bool leased;
    bool listening;
    esp_err_t error;
    uint8_t channel; /* argument for the set-channel job */
    uint8_t first_channel;
    uint8_t channel_count;
    PmfEngine* engine; /* PSRAM is fine: plain reads and writes only */
    char status[40];
};

/* Loaded and stored atomically only (no read-modify-write), so these may
 * live in .bss. `callback_count` points into the internal-RAM radio. */
static PmfRadio* owner;
static uint32_t* callback_count;

static PmfRadio* enter(void) {
    uint32_t* count = __atomic_load_n(&callback_count, __ATOMIC_ACQUIRE);
    if(count) __atomic_fetch_add(count, 1, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&owner, __ATOMIC_ACQUIRE);
}

static void leave(void) {
    uint32_t* count = __atomic_load_n(&callback_count, __ATOMIC_ACQUIRE);
    if(count) __atomic_fetch_sub(count, 1, __ATOMIC_RELEASE);
}

/* Runs on the Wi-Fi task, one frame at a time: the engine has a single
 * writer, and the worker reads it only after pmf_radio_stop() drained. */
static void rx_frame(void* buffer, wifi_promiscuous_pkt_type_t type) {
    PmfRadio* r = enter();
    if(r && (type == WIFI_PKT_MGMT || type == WIFI_PKT_DATA)) {
        const wifi_promiscuous_pkt_t* pkt = buffer;
        size_t len = pkt->rx_ctrl.sig_len;
        /* sig_len includes the 4-byte FCS; drop it so the IE walk never
         * reads FCS bytes as an element. */
        if(len > 4 && len <= 2500) {
            len -= 4;
            if(pmf_engine_feed(
                   r->engine,
                   pkt->payload,
                   len,
                   (int8_t)pkt->rx_ctrl.rssi,
                   (uint8_t)pkt->rx_ctrl.channel,
                   type == WIFI_PKT_DATA)) {
                __atomic_fetch_add(&r->found, 1, __ATOMIC_RELAXED);
            }
        }
    }
    leave();
}

/* ---- jobs run on the firmware's Wi-Fi worker while we hold the lease ---- */

static void job_setup(void* context) {
    PmfRadio* r = context;
    wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA};
    r->error = esp_wifi_set_promiscuous_filter(&filter);
    if(r->error == ESP_OK) r->error = esp_wifi_set_promiscuous_rx_cb(rx_frame);
    if(r->error == ESP_OK) r->error = esp_wifi_set_promiscuous(true);
    if(r->error == ESP_OK) {
        wifi_country_t country;
        if(esp_wifi_get_country(&country) == ESP_OK && country.nchan > 0) {
            r->first_channel = country.schan;
            r->channel_count = country.nchan;
        }
    }
}

static void job_set_channel(void* context) {
    PmfRadio* r = context;
    r->error = esp_wifi_set_channel(r->channel, WIFI_SECOND_CHAN_NONE);
}

static void job_teardown(void* context) {
    (void)context;
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(NULL);
}

/* ---- public API ---- */

PmfRadio* pmf_radio_alloc(void) {
    PmfRadio* r = heap_caps_calloc(1, sizeof(*r), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if(!r) return NULL;
    r->engine = heap_caps_calloc(1, sizeof(PmfEngine), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if(!r->engine) r->engine = calloc(1, sizeof(PmfEngine));
    if(!r->engine) {
        free(r);
        return NULL;
    }
    strcpy(r->status, "Ready");
    return r;
}

void pmf_radio_free(PmfRadio* r) {
    if(!r) return;
    pmf_radio_stop(r);
    free(r->engine);
    free(r);
}

static void clamp_channels(PmfRadio* r) {
    uint8_t first = r->first_channel;
    uint8_t count = r->channel_count;
    if(first < 1 || first > PMF_LAST_CHANNEL_MAX || count == 0) {
        first = PMF_FIRST_CHANNEL_DEFAULT;
        count = PMF_CHANNEL_COUNT_DEFAULT;
    }
    if((unsigned)first + count - 1 > PMF_LAST_CHANNEL_MAX) {
        count = (uint8_t)(PMF_LAST_CHANNEL_MAX - first + 1);
    }
    r->first_channel = first;
    r->channel_count = count;
}

bool pmf_radio_start(PmfRadio* r) {
    if(r->leased) return true;
    __atomic_store_n(&r->found, 0, __ATOMIC_RELAXED);
    r->first_channel = PMF_FIRST_CHANNEL_DEFAULT;
    r->channel_count = PMF_CHANNEL_COUNT_DEFAULT;
    pmf_engine_reset(r->engine);

    if(!wlan_hal_survey_begin(true)) {
        snprintf(r->status, sizeof(r->status), "%s", wlan_hal_survey_status());
        return false;
    }
    r->leased = true;
    __atomic_store_n(&callback_count, &r->callbacks, __ATOMIC_RELEASE);
    __atomic_store_n(&owner, r, __ATOMIC_RELEASE);

    r->error = ESP_FAIL; /* stays set if the job never runs */
    if(!wlan_hal_survey_run(job_setup, r) || r->error != ESP_OK) {
        esp_err_t error = r->error;
        pmf_radio_stop(r);
        snprintf(r->status, sizeof(r->status), "Wi-Fi setup failed (0x%x)", (unsigned)error);
        return false;
    }
    clamp_channels(r);
    r->listening = true;
    strcpy(r->status, "Listening");
    return true;
}

void pmf_radio_channels(PmfRadio* r, uint8_t* first, uint8_t* count) {
    *first = r->first_channel;
    *count = r->channel_count;
}

bool pmf_radio_set_channel(PmfRadio* r, uint8_t channel) {
    if(!r->listening) return false;
    r->channel = channel;
    r->error = ESP_FAIL;
    return wlan_hal_survey_run(job_set_channel, r) && r->error == ESP_OK;
}

uint32_t pmf_radio_found(PmfRadio* r) {
    return __atomic_load_n(&r->found, __ATOMIC_RELAXED);
}

void pmf_radio_stop(PmfRadio* r) {
    if(!r->leased) return;
    /* New callbacks now see no owner and skip the engine. */
    __atomic_store_n(&owner, NULL, __ATOMIC_RELEASE);
    wlan_hal_survey_run(job_teardown, r);
    /* Wait for callbacks that started before `owner` was cleared. Each
     * only parses one bounded frame, so this cannot hang. */
    while(__atomic_load_n(&r->callbacks, __ATOMIC_ACQUIRE)) furi_delay_ms(1);
    __atomic_store_n(&callback_count, NULL, __ATOMIC_RELEASE);
    r->listening = false;
    wlan_hal_survey_end(); /* only after our callbacks have drained */
    r->leased = false;
    if(strcmp(wlan_hal_survey_status(), "RADIO RESTORE FAILED") == 0) {
        strcpy(r->status, "Radio restore failed");
    }
}

const PmfEngine* pmf_radio_engine(PmfRadio* r) {
    return r->engine;
}

const char* pmf_radio_error(PmfRadio* r) {
    return r->status;
}
