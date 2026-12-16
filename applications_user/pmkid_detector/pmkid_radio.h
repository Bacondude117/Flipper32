/*
 * pmkid_radio.h - drives the ESP32-S3's own Wi-Fi radio for PMKID detector.
 *
 * Takes the firmware's exclusive survey lease, puts the radio in
 * promiscuous mode (management + data frames) and hops channels, feeding
 * every frame to the frame engine. Modeled on the wardriver survey code.
 * All calls are blocking and must run on an app worker thread, never on
 * the GUI thread or from a radio callback.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pmkid_engine.h"

typedef struct PmkidRadio PmkidRadio;

PmkidRadio* pmkid_radio_alloc(void);
void pmkid_radio_free(PmkidRadio* radio);

/* Take the radio and start listening. On failure returns false and
 * pmkid_radio_error() says why. */
bool pmkid_radio_start(PmkidRadio* radio);

/* Channels to hop over (the radio's country setting, 1-11 by default). */
void pmkid_radio_channels(PmkidRadio* radio, uint8_t* first, uint8_t* count);

/* Move to a channel. False if the driver refused it. */
bool pmkid_radio_set_channel(PmkidRadio* radio, uint8_t channel);

/* APs found so far (safe to call while listening). */
uint32_t pmkid_radio_found(PmkidRadio* radio);

/* Stop listening, drain callbacks and give the radio back. After this
 * the engine is stable and can be read. Safe to call more than once. */
void pmkid_radio_stop(PmkidRadio* radio);

/* The parsed APs. Read only after pmkid_radio_stop(). */
const PmkidEngine* pmkid_radio_engine(PmkidRadio* radio);

/* Last error text for the user. */
const char* pmkid_radio_error(PmkidRadio* radio);
