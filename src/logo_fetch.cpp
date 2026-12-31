#include "network.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>

class LogoStream : public Stream {
private:
    uint8_t* _buf;
    size_t _cap;
    size_t _len;

public:
    LogoStream(uint8_t* buf, size_t cap) : _buf(buf), _cap(cap), _len(0) {}

    size_t write(uint8_t data) override {
        if (_len < _cap) {
            _buf[_len++] = data;
            return 1;
        }
        return 0; // Buffer full
    }

    size_t write(const uint8_t *buffer, size_t size) override {
        size_t space = _cap - _len;
        size_t toWrite = (size < space) ? size : space;
        if (toWrite > 0) {
            memcpy(_buf + _len, buffer, toWrite);
            _len += toWrite;
        }
        return toWrite;
    }

    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
};

// ------------------------------------------------------------------
// Private: Download logo to PSRAM
// ------------------------------------------------------------------

bool downloadLogo(const char* url, NetworkResult& result) {
    if (!url || url[0] == '\0' || WiFi.status() != WL_CONNECTED) return false;

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    http.begin(url);
    Serial.printf("[UI] Downloading logo from: %s\n", url);
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[UI] Download failed: GET %s returned %d\n", url, code);
        http.end();
        return false;
    }

    int len = http.getSize();
    Serial.printf("[UI] Content-Length: %d bytes\n", len);
    // Add 32 bytes padding to safely inject the dummy JFIF block if needed
    size_t allocSz = ((len > 0) ? (size_t)len : 2500 * 1024) + 32;

    if (len <= 0) Serial.println("[UI] Logo size unknown (chunked?) - using 2.5MB buffer");

    if (allocSz > 3000 * 1024) {
        Serial.printf("[UI] Logo too large: %d bytes\n", len);
        http.end();
        return false;
    }

    // The UI may still be drawing the previous image. Never reuse its bytes.
    result.logo = (uint8_t*)heap_caps_malloc(allocSz, MALLOC_CAP_SPIRAM);
    if (!result.logo) { http.end(); return false; }

    // Use custom Stream wrapper to properly handle chunked decoding (writeToStream handles the decoding chunk headers)
    LogoStream ls(result.logo, allocSz - 32);
    int written = http.writeToStream(&ls);
    http.end();

    if (written <= 0) {
        Serial.printf("[UI] Download failed or empty: %d\n", written);
        return false;
    }

    if (len > 0 && written != len) {
        Serial.printf("[UI] Download mismatch: expected %d, got %d\n", len, written);
        return false;
    }

    size_t rx = (size_t)written;


    if (rx > 4) {
        Serial.printf("[UI] Header bytes: %02X %02X %02X %02X\n",
                      result.logo[0], result.logo[1], result.logo[2], result.logo[3]);
    }

    // LVGL v9 BUG WORKAROUND:
    // LVGL's internal `is_jpg()` strictly requires an APP0 "JFIF" marker block
    // to identify a JPEG, but many APIs return valid stripped JPEGs (e.g. FF D8 FF DB...).
    // If we detect a stripped JPEG, we inject a dummy JFIF APP0 block.
    if (rx > 4 && result.logo[0] == 0xFF && result.logo[1] == 0xD8 && result.logo[2] == 0xFF && result.logo[3] != 0xE0) {
        const uint8_t jfif_app0[18] = {
            0xFF, 0xE0, 0x00, 0x10,
            0x4A, 0x46, 0x49, 0x46, 0x00,
            0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
        };

        // Ensure we have enough capacity
        if (rx + 18 <= allocSz) {
            memmove(&result.logo[2 + 18], &result.logo[2], rx - 2);
            memcpy(&result.logo[2], jfif_app0, 18);
            rx += 18;
            Serial.println("[UI] Applied dummy JFIF APP0 header to bypass LVGL v9 bug");
        } else {
            Serial.println("[UI] Buffer too small to inject JFIF header!");
        }
    }

    result.length = rx;
    return true;
}
