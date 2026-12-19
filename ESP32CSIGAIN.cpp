#include "ESP32CSIGAIN.h"
#include <esp_netif.h>
#include <lwip/inet.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if !(CONFIG_IDF_TARGET_ESP32 || CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32C6)
#error "ESP32CSIGAIN v0.1.0 supports only ESP32, ESP32-S3, ESP32-C3 and ESP32-C6."
#endif

namespace esp32csi {
namespace {
constexpr UBaseType_t CSI_QUEUE_DEPTH = 8;

bool appendJson(char *dst, size_t capacity, size_t &used, const char *format, ...) {
    if (!dst || used >= capacity) return false;
    va_list args;
    va_start(args, format);
    int n = vsnprintf(dst + used, capacity - used, format, args);
    va_end(args);
    if (n < 0 || static_cast<size_t>(n) >= capacity - used) return false;
    used += static_cast<size_t>(n);
    return true;
}

bool macIsZero(const uint8_t mac[6]) {
    for (uint8_t i = 0; i < 6; ++i) if (mac[i] != 0) return false;
    return true;
}
}

Receiver::Receiver()
    : _queue(nullptr), _calibrationTarget(100), _calibrationCount(0),
      _activityPercent(1), _calibrated(false), _running(false),
      _hasFrame(false), _newFrame(false), _received(0), _dropped(0),
      _invalid(0), _sequence(0), _pingHandle(nullptr) {
    memset(&_latest, 0, sizeof(_latest));
    memset(_features, 0, sizeof(_features));
    memset(_mean, 0, sizeof(_mean));
    memset(_m2, 0, sizeof(_m2));
    memset(_stddev, 0, sizeof(_stddev));
    memset(_lastError, 0, sizeof(_lastError));
}

Receiver::~Receiver() { end(); }

bool Receiver::begin(const Config &config) {
    if (_running) return true;
    _config = config;
    _calibrationTarget = config.calibrationFrames ? config.calibrationFrames : 100;
    _calibrationCount = 0;
    _calibrated = false;
    _activityPercent = 1;
    memset(_mean, 0, sizeof(_mean));
    memset(_m2, 0, sizeof(_m2));
    memset(_stddev, 0, sizeof(_stddev));
    _received = _dropped = _invalid = _sequence = 0;
    _hasFrame = _newFrame = false;
    _lastError[0] = '\0';

    wifi_mode_t mode;
    esp_err_t err = esp_wifi_get_mode(&mode);
    if (err != ESP_OK || (mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA)) {
        snprintf(_lastError, sizeof(_lastError), "Start Wi-Fi STA and connect before Receiver.begin(). (%s)", esp_err_to_name(err));
        return false;
    }

    if (_config.filterByAccessPoint && macIsZero(_config.accessPointBssid)) {
        wifi_ap_record_t apInfo = {};
        err = esp_wifi_sta_get_ap_info(&apInfo);
        if (err != ESP_OK) {
            snprintf(_lastError, sizeof(_lastError), "Cannot read connected AP BSSID: %s", esp_err_to_name(err));
            return false;
        }
        memcpy(_config.accessPointBssid, apInfo.bssid, sizeof(_config.accessPointBssid));
    }

    _queue = xQueueCreate(CSI_QUEUE_DEPTH, sizeof(QueuedFrame));
    if (!_queue) {
        snprintf(_lastError, sizeof(_lastError), "Not enough RAM for CSI queue.");
        return false;
    }

    _running = true;
    if (!configureCsi()) {
        _running = false;
        vQueueDelete(_queue);
        _queue = nullptr;
        return false;
    }
    return true;
}

bool Receiver::configureCsi() {
    esp_err_t err;
#if CONFIG_IDF_TARGET_ESP32C6
    // ESP32-C6 uses the newer CSI configuration structure in IDF 6.x.
    wifi_csi_config_t csiConfig = {};
    csiConfig.enable = true;
    csiConfig.acquire_csi_legacy = true;
    csiConfig.acquire_csi_ht20 = true;
    csiConfig.acquire_csi_ht40 = true;
    csiConfig.acquire_csi_su = false;
    csiConfig.acquire_csi_mu = false;
    csiConfig.acquire_csi_dcm = false;
    csiConfig.acquire_csi_beamformed = false;
    csiConfig.acquire_csi_he_stbc = 2;
    csiConfig.val_scale_cfg = false;
    csiConfig.dump_ack_en = false;
    csiConfig.reserved = false;
#else
    // Original ESP32, ESP32-S3 and ESP32-C3 use the legacy CSI config layout.
    wifi_csi_config_t csiConfig = {};
    csiConfig.lltf_en = true;
    csiConfig.htltf_en = false;
    csiConfig.stbc_htltf2_en = false;
    csiConfig.ltf_merge_en = true;
    csiConfig.channel_filter_en = true;
    csiConfig.manu_scale = true;
    csiConfig.shift = true;
#endif
    err = esp_wifi_set_csi_config(&csiConfig);
    if (err != ESP_OK) {
        snprintf(_lastError, sizeof(_lastError), "esp_wifi_set_csi_config: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_wifi_set_csi_rx_cb(&Receiver::csiCallback, this);
    if (err != ESP_OK) {
        snprintf(_lastError, sizeof(_lastError), "esp_wifi_set_csi_rx_cb: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_wifi_set_csi(true);
    if (err != ESP_OK) {
        esp_wifi_set_csi_rx_cb(nullptr, nullptr);
        snprintf(_lastError, sizeof(_lastError), "esp_wifi_set_csi(true): %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void Receiver::end() {
    stopRouterPing();
    // Stop accepting new work before unregistering the callback.
    _running = false;
    if (_queue) {
        esp_wifi_set_csi(false);
        esp_wifi_set_csi_rx_cb(nullptr, nullptr);
        vQueueDelete(_queue);
        _queue = nullptr;
    }
}

void Receiver::csiCallback(void *context, wifi_csi_info_t *info) {
    if (!context) return;
    static_cast<Receiver *>(context)->onCsi(info);
}

void Receiver::onCsi(wifi_csi_info_t *info) {
    if (!_running || !_queue || !info || !info->buf || info->len < 4) {
        ++_invalid;
        return;
    }
    if (_config.filterByAccessPoint &&
        memcmp(info->mac, _config.accessPointBssid, sizeof(_config.accessPointBssid)) != 0) {
        return;
    }
    QueuedFrame frame = {};
    frame.timestampUs = info->rx_ctrl.timestamp;
    frame.rssi = info->rx_ctrl.rssi;
    frame.channel = info->rx_ctrl.channel;
    frame.firstWordInvalid = info->first_word_invalid ? 1 : 0;
    memcpy(frame.sourceMac, info->mac, sizeof(frame.sourceMac));
    frame.rawLength = info->len > MAX_CSI_BYTES ? MAX_CSI_BYTES : info->len;
    memcpy(frame.raw, info->buf, frame.rawLength);
    ++_received;
    if (xQueueSend(_queue, &frame, 0) != pdTRUE) ++_dropped;
}

void Receiver::update() {
    if (!_running || !_queue) return;
    QueuedFrame frame;
    while (xQueueReceive(_queue, &frame, 0) == pdTRUE) processFrame(frame);
}

void Receiver::processFrame(const QueuedFrame &queued) {
    float features[FEATURE_COUNT];
    if (!ESP32CSIGAINMath::extractFeatures(queued.raw, queued.rawLength,
                                           queued.firstWordInvalid != 0, features)) {
        ++_invalid;
        return;
    }
    memcpy(_features, features, sizeof(_features));
    ++_sequence;

    if (!_calibrated) {
        ++_calibrationCount;
        const float n = static_cast<float>(_calibrationCount);
        for (uint8_t i = 0; i < FEATURE_COUNT; ++i) {
            const float delta = features[i] - _mean[i];
            _mean[i] += delta / n;
            const float delta2 = features[i] - _mean[i];
            _m2[i] += delta * delta2;
        }
        _activityPercent = 1;
        if (_calibrationCount >= _calibrationTarget) {
            for (uint8_t i = 0; i < FEATURE_COUNT; ++i) {
                _stddev[i] = (_calibrationCount > 1)
                    ? sqrtf(_m2[i] / static_cast<float>(_calibrationCount - 1))
                    : 0.0f;
            }
            _calibrated = true;
        }
    } else {
        const uint8_t newScore = ESP32CSIGAINMath::activityScore(features, _mean, _stddev);
        _activityPercent = static_cast<uint8_t>(0.75f * _activityPercent + 0.25f * newScore + 0.5f);
    }

    _latest.sequence = _sequence;
    _latest.timestampUs = queued.timestampUs;
    _latest.rssi = queued.rssi;
    _latest.channel = queued.channel;
    _latest.firstWordInvalid = queued.firstWordInvalid;
    memcpy(_latest.sourceMac, queued.sourceMac, sizeof(_latest.sourceMac));
    _latest.rawLength = queued.rawLength;
    memcpy(_latest.raw, queued.raw, queued.rawLength);
    _hasFrame = true;
    _newFrame = true;
}

bool Receiver::available() const { return _newFrame; }

bool Receiver::getLatestFrame(CSIFrame &out) {
    if (!_hasFrame) return false;
    memcpy(&out, &_latest, sizeof(out));
    _newFrame = false;
    return true;
}

bool Receiver::getLatestFeatures(float out[FEATURE_COUNT]) const {
    if (!_hasFrame || !out) return false;
    memcpy(out, _features, sizeof(_features));
    return true;
}

void Receiver::startCalibration(uint16_t frames) {
    _calibrationTarget = frames ? frames : 100;
    _calibrationCount = 0;
    _calibrated = false;
    _activityPercent = 1;
    memset(_mean, 0, sizeof(_mean));
    memset(_m2, 0, sizeof(_m2));
    memset(_stddev, 0, sizeof(_stddev));
}

uint16_t Receiver::calibrationProgress() const {
    if (_calibrated) return _calibrationTarget;
    return _calibrationCount > _calibrationTarget ? _calibrationTarget : _calibrationCount;
}

bool Receiver::startRouterPing(uint16_t intervalMs) {
    if (!_running) {
        snprintf(_lastError, sizeof(_lastError), "Call begin() before startRouterPing().");
        return false;
    }
    if (_pingHandle) return true;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!sta) {
        snprintf(_lastError, sizeof(_lastError), "Wi-Fi STA netif not found.");
        return false;
    }
    esp_netif_ip_info_t ipInfo = {};
    esp_err_t err = esp_netif_get_ip_info(sta, &ipInfo);
    if (err != ESP_OK || ipInfo.gw.addr == 0) {
        snprintf(_lastError, sizeof(_lastError), "IPv4 gateway unavailable: %s", esp_err_to_name(err));
        return false;
    }
    esp_ping_config_t pingConfig = ESP_PING_DEFAULT_CONFIG();
    pingConfig.count = 0;
    pingConfig.interval_ms = intervalMs < 20 ? 20 : intervalMs;
    pingConfig.task_stack_size = 3072;
    pingConfig.data_size = 1;
    pingConfig.target_addr.u_addr.ip4.addr = ipInfo.gw.addr;
    pingConfig.target_addr.type = ESP_IPADDR_TYPE_V4;
    esp_ping_callbacks_t callbacks = {};
    err = esp_ping_new_session(&pingConfig, &callbacks, &_pingHandle);
    if (err != ESP_OK) {
        _pingHandle = nullptr;
        snprintf(_lastError, sizeof(_lastError), "esp_ping_new_session: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_ping_start(_pingHandle);
    if (err != ESP_OK) {
        esp_ping_delete_session(_pingHandle);
        _pingHandle = nullptr;
        snprintf(_lastError, sizeof(_lastError), "esp_ping_start: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void Receiver::stopRouterPing() {
    if (!_pingHandle) return;
    esp_ping_stop(_pingHandle);
    esp_ping_delete_session(_pingHandle);
    _pingHandle = nullptr;
}

bool Receiver::captureFingerprint(float x, float y, float z) {
    if (!_hasFrame) return false;
    return _position.addFingerprint(x, y, z, _features);
}

bool Receiver::estimatePosition(PositionEstimate &out, uint8_t k) const {
    if (!_hasFrame) {
        out = {false, 0, 0, 0, 0, 0};
        return false;
    }
    return _position.estimate(_features, out, k);
}

void Receiver::getStatistics(Statistics &out) const {
    out.received = _received;
    out.dropped = _dropped;
    out.invalid = _invalid;
}

size_t Receiver::toJson(char *destination, size_t capacity, bool includeRawIq) const {
    if (!destination || capacity == 0) return 0;
    destination[0] = '\0';
    size_t used = 0;
    const int rssi = _hasFrame ? _latest.rssi : 0;
    const unsigned channel = _hasFrame ? _latest.channel : 0;
    char sourceMac[18] = "00:00:00:00:00:00";
    if (_hasFrame) {
        snprintf(sourceMac, sizeof(sourceMac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 _latest.sourceMac[0], _latest.sourceMac[1], _latest.sourceMac[2],
                 _latest.sourceMac[3], _latest.sourceMac[4], _latest.sourceMac[5]);
    }
    if (!appendJson(destination, capacity, used,
        "{\"ok\":true,\"has_frame\":%s,\"sequence\":%lu,\"timestamp_us\":%lu,\"source_mac\":\"%s\",\"rssi_dbm\":%d,\"channel\":%u,\"raw_length\":%u,\"first_word_invalid\":%s,\"activity_percent\":%u,\"activity_model\":\"baseline_stddev\",\"calibrated\":%s,\"calibration_progress\":%u,\"calibration_target\":%u,\"received\":%lu,\"dropped\":%lu,\"invalid\":%lu,\"features\":[",
        _hasFrame ? "true" : "false", (unsigned long)_latest.sequence,
        (unsigned long)_latest.timestampUs, sourceMac, rssi, channel,
        _hasFrame ? _latest.rawLength : 0,
        (_hasFrame && _latest.firstWordInvalid) ? "true" : "false",
        _activityPercent, _calibrated ? "true" : "false", calibrationProgress(), _calibrationTarget,
        (unsigned long)_received, (unsigned long)_dropped, (unsigned long)_invalid)) return 0;

    for (uint8_t i = 0; i < FEATURE_COUNT; ++i) {
        if (!appendJson(destination, capacity, used, "%s%.3f", i ? "," : "", _features[i])) return 0;
    }
    PositionEstimate position;
    const bool hasPosition = estimatePosition(position, 3);
    if (!appendJson(destination, capacity, used,
        "],\"position\":{\"valid\":%s,\"x\":%.3f,\"y\":%.3f,\"z\":%.3f,\"match_score_percent\":%.1f,\"neighbors\":%u}",
        hasPosition ? "true" : "false", hasPosition ? position.x : 0.0f,
        hasPosition ? position.y : 0.0f, hasPosition ? position.z : 0.0f,
        hasPosition ? position.matchScorePercent : 0.0f,
        hasPosition ? position.neighborsUsed : 0)) return 0;

    if (includeRawIq) {
        if (!appendJson(destination, capacity, used,
                        ",\"iq_encoding\":\"signed_int8_interleaved_q_i\",\"iq\":[")) return 0;
        if (_hasFrame) {
            for (uint16_t i = 0; i < _latest.rawLength; ++i) {
                if (!appendJson(destination, capacity, used, "%s%d", i ? "," : "", _latest.raw[i])) return 0;
            }
        }
        if (!appendJson(destination, capacity, used, "]")) return 0;
    }
    if (!appendJson(destination, capacity, used, "}")) return 0;
    return used;
}
}
