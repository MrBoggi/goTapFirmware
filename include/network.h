#pragma once

#include "api_client.h"
#include <stddef.h>

enum class Request { Display, List, Pour, Main, Development };

// One slot, handed off by FreeRTOS queues. Only the worker owns this object
// between enqueue and completion. The UI takes ownership of any logo bytes.
struct NetworkResult {
    Request request;
    bool ok;
    TapData display;
    TapList list;
    uint8_t* logo;
    size_t length;
};

bool downloadLogo(const char* url, NetworkResult& result);
bool networkStart();
bool networkBusy();
bool networkSubmit(Request request, const char* keg = nullptr, float liters = 0);
NetworkResult* networkPoll();
