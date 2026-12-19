#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ESP32CSIGAINMath {
constexpr size_t FEATURE_COUNT = 16;
struct Subcarrier {
    int8_t i;
    int8_t q;
    float amplitude;
    float phaseRadians;
};

bool decodeSubcarriers(const int8_t *iq, size_t byteCount, bool firstWordInvalid,
                       Subcarrier *out, size_t capacity, size_t &written);

// Raw CSI bytes are interpreted as interleaved signed Q/I byte pairs (imaginary then real).
// This matches the byte-oriented CSI payload used by ESP32, S3, C3 and C6
// in Espressif's current csi_recv_router example.
bool extractFeatures(const int8_t *iq, size_t byteCount, bool firstWordInvalid,
                     float out[FEATURE_COUNT]);

float normalizedDistance(const float a[FEATURE_COUNT],
                         const float b[FEATURE_COUNT]);
uint8_t activityScore(const float features[FEATURE_COUNT],
                      const float mean[FEATURE_COUNT],
                      const float stddev[FEATURE_COUNT]);
}
