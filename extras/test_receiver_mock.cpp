#include "ESP32CSIGAIN.h"
#include <esp_netif.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <new>

struct FakeQueue {
    unsigned char items[8][1024];
    unsigned head;
    unsigned tail;
    unsigned count;
    unsigned itemSize;
};
struct esp_netif_t {};

static wifi_csi_cb_t g_csiCallback = nullptr;
static void *g_csiContext = nullptr;
static wifi_csi_config_t g_lastCsiConfig = {};
static bool g_csiEnabled = false;
static bool g_pingStarted = false;
static const uint8_t g_apMac[6] = {1, 2, 3, 4, 5, 6};
static esp_netif_t g_netif;

QueueHandle_t xQueueCreate(UBaseType_t depth, unsigned itemSize) {
    if (depth != 8 || itemSize > sizeof(FakeQueue::items[0])) return nullptr;
    FakeQueue *queue = new FakeQueue();
    memset(queue, 0, sizeof(*queue));
    queue->itemSize = itemSize;
    return queue;
}
BaseType_t xQueueSend(QueueHandle_t handle, const void *item, TickType_t) {
    FakeQueue *q = static_cast<FakeQueue *>(handle);
    if (!q || !item || q->count >= 8) return pdFALSE;
    memcpy(q->items[q->tail], item, q->itemSize);
    q->tail = (q->tail + 1) % 8;
    ++q->count;
    return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t handle, void *item, TickType_t) {
    FakeQueue *q = static_cast<FakeQueue *>(handle);
    if (!q || !item || q->count == 0) return pdFALSE;
    memcpy(item, q->items[q->head], q->itemSize);
    q->head = (q->head + 1) % 8;
    --q->count;
    return pdTRUE;
}
void vQueueDelete(QueueHandle_t handle) { delete static_cast<FakeQueue *>(handle); }

const char *esp_err_to_name(esp_err_t) { return "ESP_OK"; }
esp_err_t esp_wifi_get_mode(wifi_mode_t *mode) { *mode = WIFI_MODE_STA; return ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *record) {
    memcpy(record->bssid, g_apMac, sizeof(g_apMac));
    return ESP_OK;
}
esp_err_t esp_wifi_set_csi_config(const wifi_csi_config_t *config) {
    g_lastCsiConfig = *config;
    return ESP_OK;
}
esp_err_t esp_wifi_set_csi_rx_cb(wifi_csi_cb_t callback, void *context) {
    g_csiCallback = callback;
    g_csiContext = context;
    return ESP_OK;
}
esp_err_t esp_wifi_set_csi(bool enabled) { g_csiEnabled = enabled; return ESP_OK; }

esp_netif_t *esp_netif_get_handle_from_ifkey(const char *) { return &g_netif; }
int esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *info) {
    info->gw.addr = 0x0101A8C0; // 192.168.1.1 in lwIP's stored representation
    return ESP_OK;
}
int esp_ping_new_session(const esp_ping_config_t *config,
                         const esp_ping_callbacks_t *, esp_ping_handle_t *out) {
    assert(config->count == 0);
    assert(config->interval_ms >= 20);
    assert(config->target_addr.u_addr.ip4.addr == 0x0101A8C0);
    *out = reinterpret_cast<void *>(0x1234);
    return ESP_OK;
}
int esp_ping_start(esp_ping_handle_t) { g_pingStarted = true; return ESP_OK; }
int esp_ping_stop(esp_ping_handle_t) { g_pingStarted = false; return ESP_OK; }
int esp_ping_delete_session(esp_ping_handle_t) { return ESP_OK; }

static void sendFrame(int8_t amplitude, uint32_t timestamp) {
    assert(g_csiCallback != nullptr);
    int8_t bytes[64];
    for (unsigned i = 0; i < sizeof(bytes) / 2; ++i) {
        bytes[i * 2] = 0;             // Q / imaginary component
        bytes[i * 2 + 1] = amplitude; // I / real component
    }
    wifi_csi_info_t info = {};
    info.rx_ctrl.timestamp = timestamp;
    info.rx_ctrl.rssi = -42;
    info.rx_ctrl.channel = 6;
    memcpy(info.mac, g_apMac, sizeof(g_apMac));
    info.len = sizeof(bytes);
    info.first_word_invalid = 0;
    info.buf = bytes;
    g_csiCallback(g_csiContext, &info);
}

int main() {
    ESP32CSIGAIN receiver;
    ESP32CSIGAINConfig config;
    config.calibrationFrames = 2;
    assert(receiver.begin(config));
    assert(receiver.isRunning());
    assert(g_csiEnabled);
    assert(receiver.startRouterPing(20));
    assert(g_pingStarted);

    sendFrame(10, 1000);
    sendFrame(10, 2000);
    sendFrame(30, 3000);
    receiver.update();

    assert(receiver.isCalibrated());
    assert(receiver.activityPercent() > 1 && receiver.activityPercent() <= 100);
    assert(receiver.captureFingerprint(1.0f, 2.0f, 0.5f));
    ESP32CSIPosition position;
    assert(receiver.estimatePosition(position, 1));
    assert(position.valid);
    assert(position.x > 0.99f && position.x < 1.01f);

    char json[4600];
    const size_t size = receiver.toJson(json, sizeof(json), true);
    assert(size > 0);
    assert(strstr(json, "\"has_frame\":true") != nullptr);
    assert(strstr(json, "\"source_mac\":\"01:02:03:04:05:06\"") != nullptr);
    assert(strstr(json, "\"position\":{\"valid\":true") != nullptr);
    assert(strstr(json, "\"iq\":[") != nullptr);
    puts(json);

    ESP32CSIFrame frame;
    assert(receiver.getLatestFrame(frame));
    assert(frame.rawLength == 64);
    assert(frame.rssi == -42 && frame.channel == 6);
    receiver.end();
    assert(!receiver.isRunning());
    assert(!g_csiEnabled);
    assert(!g_pingStarted);
    return 0;
}
