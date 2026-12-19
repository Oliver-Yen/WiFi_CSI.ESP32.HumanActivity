#include "CSIMath.h"
#include <math.h>

namespace ESP32CSIGAINMath {
bool decodeSubcarriers(const int8_t *iq, size_t byteCount, bool firstWordInvalid,
                       Subcarrier *out, size_t capacity, size_t &written) {
    written = 0;
    if (!iq || !out || byteCount < 2) return false;
    const size_t pairs = byteCount / 2;
    const size_t start = firstWordInvalid ? 2 : 0;
    if (pairs <= start) return false;
    const size_t available = pairs - start;
    written = available < capacity ? available : capacity;
    for (size_t n = 0; n < written; ++n) {
        const size_t p = n + start;
        const int8_t q = iq[p * 2];
        const int8_t i = iq[p * 2 + 1];
        const float fi = static_cast<float>(i);
        const float fq = static_cast<float>(q);
        out[n].i = i;
        out[n].q = q;
        out[n].amplitude = sqrtf(fi * fi + fq * fq);
        out[n].phaseRadians = atan2f(fq, fi);
    }
    return written > 0;
}

bool extractFeatures(const int8_t *iq, size_t byteCount, bool firstWordInvalid,
                     float out[FEATURE_COUNT]) {
    if (!iq || !out || byteCount < 4) return false;
    size_t pairs = byteCount / 2;
    size_t start = firstWordInvalid ? 2 : 0;
    if (pairs <= start) return false;
    const size_t usable = pairs - start;
    float sums[FEATURE_COUNT] = {};
    uint16_t counts[FEATURE_COUNT] = {};
    float totalAmplitude = 0.0f;
    for (size_t n = 0; n < usable; ++n) {
        const size_t p = n + start;
        const float q = static_cast<float>(iq[p * 2]);
        const float i = static_cast<float>(iq[p * 2 + 1]);
        const float amp = sqrtf(i * i + q * q);
        totalAmplitude += amp;
        size_t bin = (n * FEATURE_COUNT) / usable;
        if (bin >= FEATURE_COUNT) bin = FEATURE_COUNT - 1;
        sums[bin] += amp;
        ++counts[bin];
    }
    if (totalAmplitude <= 0.0f) return false;
    for (size_t b = 0; b < FEATURE_COUNT; ++b) {
        out[b] = counts[b] ? sums[b] / counts[b] : 0.0f;
    }
    return true;
}

float normalizedDistance(const float a[FEATURE_COUNT],
                         const float b[FEATURE_COUNT]) {
    if (!a || !b) return INFINITY;
    float ma = 0.0f, mb = 0.0f;
    for (size_t i = 0; i < FEATURE_COUNT; ++i) {
        ma += a[i];
        mb += b[i];
    }
    ma = ma / FEATURE_COUNT;
    mb = mb / FEATURE_COUNT;
    if (ma < 0.001f) ma = 0.001f;
    if (mb < 0.001f) mb = 0.001f;
    float sum = 0.0f;
    for (size_t i = 0; i < FEATURE_COUNT; ++i) {
        const float d = (a[i] / ma) - (b[i] / mb);
        sum += d * d;
    }
    return sqrtf(sum / FEATURE_COUNT);
}

uint8_t activityScore(const float features[FEATURE_COUNT],
                      const float mean[FEATURE_COUNT],
                      const float stddev[FEATURE_COUNT]) {
    if (!features || !mean || !stddev) return 1;
    float zsum = 0.0f;
    for (size_t i = 0; i < FEATURE_COUNT; ++i) {
        float floor = mean[i] * 0.025f;
        if (floor < 1.0f) floor = 1.0f;
        float sigma = stddev[i] > floor ? stddev[i] : floor;
        zsum += fabsf(features[i] - mean[i]) / sigma;
    }
    const float z = zsum / FEATURE_COUNT;
    float excess = z - 1.0f;
    if (excess < 0.0f) excess = 0.0f;
    float score = 1.0f + 99.0f * (1.0f - expf(-0.12f * excess));
    if (score < 1.0f) score = 1.0f;
    if (score > 100.0f) score = 100.0f;
    return static_cast<uint8_t>(score + 0.5f);
}
}
