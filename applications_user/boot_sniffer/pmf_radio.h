/*
 * pmf_radio.h - drives the ESP32-S3's own Wi-Fi radio for Boot Sniffer.
 *
 * Takes the firmware's exclusive survey lease, puts the radio in
 * promiscuous mode (management + data frames) and hops channels, feeding
 * every frame to the beacon engine. Modeled on the wardriver survey code.
 * All calls are blocking and must run on an app worker thread, never on
 * the GUI thread or from a radio callback.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pmf_engine.h"

typedef struct PmfRadio PmfRadio;

PmfRadio* pmf_radio_alloc(void);
void pmf_radio_free(PmfRadio* radio);

/* Take the radio and start listening. On failure returns false and
 * pmf_radio_error() says why. */
bool pmf_radio_start(PmfRadio* radio);

/* Channels to hop over (the radio's country setting, 1-11 by default). */
void pmf_radio_channels(PmfRadio* radio, uint8_t* first, uint8_t* count);

/* Move to a channel. False if the driver refused it. */
bool pmf_radio_set_channel(PmfRadio* radio, uint8_t channel);

/* APs found so far (safe to call while listening). */
uint32_t pmf_radio_found(PmfRadio* radio);

/* Stop listening, drain callbacks and give the radio back. After this
 * the engine is stable and can be read. Safe to call more than once. */
void pmf_radio_stop(PmfRadio* radio);

/* The parsed APs. Read only after pmf_radio_stop(). */
const PmfEngine* pmf_radio_engine(PmfRadio* radio);

/* Last error text for the user. */
const char* pmf_radio_error(PmfRadio* radio);
