#pragma once
#include <Arduino.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <ping/ping_sock.h>
#include "CSIMath.h"
#include "CSIPositionEstimator.h"

namespace esp32csi {
constexpr uint16_t MAX_CSI_BYTES = 612;
constexpr uint8_t FEATURE_COUNT = ESP32CSIGAINMath::FEATURE_COUNT;

struct Config {
    bool filterByAccessPoint = true;
    uint8_t accessPointBssid[6] = {0, 0, 0, 0, 0, 0};
    uint16_t calibrationFrames = 100;
};

struct CSIFrame {
    uint32_t sequence;
    uint32_t timestampUs;
    int8_t rssi;
    uint8_t channel;
    uint8_t firstWordInvalid;
    uint8_t sourceMac[6];
    uint16_t rawLength;
    int8_t raw[MAX_CSI_BYTES]; // interleaved imaginary, real signed bytes
};

struct Statistics {
    uint32_t received;
    uint32_t dropped;
    uint32_t invalid;
};

class Receiver {
public:
    Receiver();
    ~Receiver();
    bool begin(const Config &config = Config());
    void end();
    void update();

    bool available() const;
    bool getLatestFrame(CSIFrame &out);
    bool getLatestFeatures(float out[FEATURE_COUNT]) const;

    void startCalibration(uint16_t frames = 100);
    bool isCalibrated() const { return _calibrated; }
    uint16_t calibrationProgress() const;
    uint16_t calibrationTarget() const { return _calibrationTarget; }
    uint8_t activityPercent() const { return _activityPercent; }

    // Triggers router replies, which create a repeatable CSI packet stream.
    // Requires an active Wi-Fi STA connection and a working IPv4 gateway.
    bool startRouterPing(uint16_t intervalMs = 50);
    void stopRouterPing();

    bool captureFingerprint(float x, float y, float z = 0.0f);
    bool estimatePosition(PositionEstimate &out, uint8_t k = 3) const;
    void clearFingerprints() { _position.clear(); }
    uint8_t fingerprintCount() const { return _position.size(); }

    void getStatistics(Statistics &out) const;
    bool isRunning() const { return _running; }
    const char *lastError() const { return _lastError; }
    size_t toJson(char *destination, size_t capacity, bool includeRawIq = false) const;

private:
    struct QueuedFrame {
        uint32_t timestampUs;
        int8_t rssi;
        uint8_t channel;
        uint8_t firstWordInvalid;
        uint8_t sourceMac[6];
        uint16_t rawLength;
        int8_t raw[MAX_CSI_BYTES];
    };

    static void csiCallback(void *context, wifi_csi_info_t *info);
    void onCsi(wifi_csi_info_t *info);
    void processFrame(const QueuedFrame &queued);
    bool configureCsi();

    Config _config;
    QueueHandle_t _queue;
    CSIFrame _latest;
    float _features[FEATURE_COUNT];
    float _mean[FEATURE_COUNT];
    float _m2[FEATURE_COUNT];
    float _stddev[FEATURE_COUNT];
    uint16_t _calibrationTarget;
    uint16_t _calibrationCount;
    uint8_t _activityPercent;
    bool _calibrated;
    bool _running;
    bool _hasFrame;
    bool _newFrame;
    uint32_t _received;
    uint32_t _dropped;
    uint32_t _invalid;
    uint32_t _sequence;
    char _lastError[96];
    esp_ping_handle_t _pingHandle;
    CSIPositionEstimator _position;
};
}

using ESP32CSIGAIN = esp32csi::Receiver;
using ESP32CSIGAINConfig = esp32csi::Config;
using ESP32CSIFrame = esp32csi::CSIFrame;
using ESP32CSIPosition = esp32csi::PositionEstimate;
using ESP32CSIStatistics = esp32csi::Statistics;
