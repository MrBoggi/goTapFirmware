#include "network.h"
#include "settings.h"
#include "wifi_manager.h"
#include <cstdio>
#include <cstdlib>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

struct Job {
    Request request;
    char tap[32];
    char keg[API_STR_LEN];
    float liters;
};

static QueueHandle_t jobs;
static QueueHandle_t done;
static NetworkResult result;
static bool busy; // Accessed only from the LVGL task.

static void networkWorker(void*) {
    wifiConnect();
    for (;;) {
        Job job{};
        wifiReconnectIfNeeded();
        if (xQueueReceive(jobs, &job, pdMS_TO_TICKS(1000)) != pdTRUE) continue;
        result = {};
        result.request = job.request;
        switch (job.request) {
            case Request::Display:
                result.ok = fetchTapDisplay(result.display, job.tap);
                if (result.ok && !result.display.isEmpty &&
                    !downloadLogo(result.display.logoUrl, result)) {
                    free(result.logo);
                    result.logo = nullptr;
                }
                break;
            case Request::List:
                result.ok = fetchTapsList(result.list);
                break;
            case Request::Pour:
                result.ok = postPour(job.keg, job.liters, job.tap);
                break;
            case Request::Main:
            case Request::Development:
                result.ok = updateTapBranch(job.tap, job.request == Request::Main ? "main" : "development");
                break;
        }
        NetworkResult* completed = &result;
        xQueueSend(done, &completed, portMAX_DELAY);
    }
}

bool networkStart() {
    jobs = xQueueCreate(1, sizeof(Job));
    done = xQueueCreate(1, sizeof(NetworkResult*));
    if (jobs && done && xTaskCreate(networkWorker, "tap-http", 12288, nullptr, 1, nullptr) == pdPASS) return true;
    if (jobs) vQueueDelete(jobs);
    if (done) vQueueDelete(done);
    jobs = done = nullptr;
    return false;
}

bool networkBusy() { return busy; }

bool networkSubmit(Request request, const char* keg, float liters) {
    if (!jobs || busy) return false;
    Job job{};
    job.request = request;
    snprintf(job.tap, sizeof(job.tap), "%s", settingsGetTapId());
    if (keg) snprintf(job.keg, sizeof(job.keg), "%s", keg);
    job.liters = liters;
    busy = xQueueSend(jobs, &job, 0) == pdTRUE;
    return busy;
}

NetworkResult* networkPoll() {
    NetworkResult* completed = nullptr;
    if (!done || xQueueReceive(done, &completed, 0) != pdTRUE) return nullptr;
    busy = false;
    return completed;
}
