#pragma once
#include <stdint.h>
#include <stddef.h>

// Extractor helper to bypass LVGL v9 memory size bug
static bool getJpegSize(const uint8_t* data, size_t len, int32_t* w, int32_t* h) {
    if (len < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    size_t i = 2;
    while (len - i >= 9) {
        if (data[i] == 0xFF) {
            uint8_t marker = data[i + 1];
            if (marker == 0xFF) { i++; continue; } // Padding bytes
            if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) { // SOF markers contain dimensions
                *h = (data[i + 5] << 8) | data[i + 6];
                *w = (data[i + 7] << 8) | data[i + 8];
                return true;
            }
            if (marker == 0xDA || marker == 0xD9) { // SOS (Start of Scan) or EOI
                break;
            }
            size_t block_len = (data[i + 2] << 8) | data[i + 3];
            if (block_len < 2 || block_len > len - i - 2) return false;
            i += 2 + block_len;
        } else {
            i++;
        }
    }
    return false;
}

static bool getPngSize(const uint8_t* data, size_t len, int32_t* w, int32_t* h) {
    if (len < 24) return false;
    // PNG signature
    if (data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47) {
        // IHDR chunk: width is at offset 16, height at 20
        if (data[16] || data[17] || data[20] || data[21]) return false;
        *w = (data[16] << 24) | (data[17] << 16) | (data[18] << 8) | data[19];
        *h = (data[20] << 24) | (data[21] << 16) | (data[22] << 8) | data[23];
        return true;
    }
    return false;
}
