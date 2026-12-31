// Exercise the firmware worker against simulated FreeRTOS queues and a delayed API.
#include "network.h"
#include "logo_dimensions.h"
#include <freertos/queue.h>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
struct Queue {
    std::vector<unsigned char> bytes;
    bool full = false;
};
static std::mutex lock;
static std::condition_variable ready;
static bool shutdownRequested;
static std::thread worker;
static std::vector<Queue*> queues;
static std::atomic<int> pours{0};
static std::atomic<bool> releasePour{false};
static std::atomic<bool> offline{false};
struct Shutdown {};

Queue* xQueueCreate(int capacity, size_t size) {
    assert(capacity == 1);
    Queue* q = new Queue;
    q->bytes.resize(size);
    queues.push_back(q);
    return q;
}
void vQueueDelete(Queue* q) { delete q; }
int xQueueSend(Queue* q, const void* data, int) {
    std::lock_guard<std::mutex> guard(lock);
    if (q->full) return 0;
    std::memcpy(q->bytes.data(), data, q->bytes.size());
    q->full = true;
    ready.notify_one();
    return 1;
}
int xQueueReceive(Queue* q, void* data, int ticks) {
    std::unique_lock<std::mutex> guard(lock);
    if (ticks) ready.wait(guard, [&]{ return shutdownRequested || q->full; });
    if (shutdownRequested) throw Shutdown{};
    if (!q->full) return 0;
    std::memcpy(data, q->bytes.data(), q->bytes.size());
    q->full = false;
    return 1;
}
int xTaskCreate(void (*fn)(void*), const char*, int, void*, int, void*) {
    worker = std::thread([fn] { try { fn(nullptr); } catch (Shutdown&) {} });
    return 1;
}

const char* settingsGetTapId() { return "2"; }
void wifiConnect() {}
void wifiReconnectIfNeeded() {}
bool fetchTapDisplay(TapData& data, const char*) {
    data.isEmpty = true;
    return !offline;
}
bool downloadLogo(const char*, NetworkResult&) { assert(false); return false; }
bool fetchTapsList(TapList& taps) {
    taps.count = 1;
    taps.taps[0].id = 42;
    return true;
}
bool updateTapBranch(const char*, const char* name) { return !std::strcmp(name, "development"); }
bool postPour(const char* keg, float liters, const char* tap) {
    ++pours;
    while (!releasePour) std::this_thread::sleep_for(1ms);
    assert(!std::strcmp(keg,"72") && liters == .5f && !std::strcmp(tap,"2"));
    return false; // Result unknown. A retry could double-count.
}
static NetworkResult* completion() {
    for (int i=0; i<1000; ++i) {
        if (auto result = networkPoll()) return result;
        std::this_thread::sleep_for(1ms);
    }
    assert(false);
    return nullptr;
}

int main() {
    assert(networkStart());
    char keg[] = "72";
    assert(networkSubmit(Request::Pour, keg, .5f));
    keg[0] = '9';
    for (int frame=0; frame<100; ++frame) {
        assert(networkBusy() && !networkPoll());
        assert(!networkSubmit(Request::Pour, "72", .5f));
        assert(!networkSubmit(Request::Display));
        std::this_thread::sleep_for(1ms);
    }
    assert(pours == 1);
    releasePour = true;
    assert(!completion()->ok && !networkBusy());
    offline = true;
    assert(networkSubmit(Request::Display) && !completion()->ok);
    offline = false;
    assert(networkSubmit(Request::Display));
    auto data = completion();
    assert(data->ok && data->display.isEmpty);
    assert(networkSubmit(Request::List) && completion()->list.taps[0].id == 42);
    assert(networkSubmit(Request::Development) && completion()->ok);
    assert(networkSubmit(Request::Main) && !completion()->ok);
    assert(pours == 1);

    { std::lock_guard<std::mutex> guard(lock); shutdownRequested = true; }
    ready.notify_one();
    worker.join();
    for (Queue* q : queues) vQueueDelete(q);

    int32_t w=0,h=0;
    const uint8_t jpeg[] = {0xff,0xd8,0xff,0xc0,0,11,8,0,32,0,64};
    for (size_t i=0; i<sizeof(jpeg); ++i) assert(!getJpegSize(jpeg,i,&w,&h));
    assert(getJpegSize(jpeg,sizeof(jpeg),&w,&h) && w == 64 && h == 32);
    assert(!getPngSize(jpeg,sizeof(jpeg),&w,&h));
}
