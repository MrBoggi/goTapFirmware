/**
 * @file wifi_manager.cpp
 * @brief WiFi connection management.
 */

#include "wifi_manager.h"
#include "gotap_config.h"


#include <Arduino.h>
#include <WiFi.h>

static uint32_t lastAttempt;

// NTP settings
static const char* NTP_SERVER = "pool.ntp.org";
static const long  GMT_OFFSET_SEC = 3600;      // CET (UTC+1)
static const int   DAYLIGHT_OFFSET_SEC = 3600; // CEST (UTC+2)

void wifiConnect() {
    WiFi.mode(WIFI_STA);
    WiFi.begin(GOTAP_WIFI_SSID, GOTAP_WIFI_PASSWORD);

    lastAttempt = millis();
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
}

void wifiReconnectIfNeeded() {
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED && now - lastAttempt >= 15000) {
        lastAttempt = now;
        WiFi.reconnect();
    }
}
