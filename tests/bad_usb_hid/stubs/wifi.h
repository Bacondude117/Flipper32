#pragma once
#include <stdbool.h>
#define RECORD_WIFI "wifi"
typedef struct Wifi Wifi;
bool wifi_is_enabled(Wifi* wifi);
void wifi_enable(Wifi* wifi);
void wifi_disable(Wifi* wifi);
