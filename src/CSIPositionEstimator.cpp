#include "CSIPositionEstimator.h"
#include <math.h>
#include <string.h>

namespace esp32csi {
CSIPositionEstimator::CSIPositionEstimator() : _count(0) {}

void CSIPositionEstimator::clear() {
    _count = 0;
    memset(_items, 0, sizeof(_items));
}

bool CSIPositionEstimator::addFingerprint(
    float x, float y, float z,
    const float features[ESP32CSIGAINMath::FEATURE_COUNT]) {
    if (!features || _count >= MAX_FINGERPRINTS) return false;
    Fingerprint &item = _items[_count++];
    item.x = x; item.y = y; item.z = z;
    memcpy(item.features, features, sizeof(item.features));
    return true;
}

bool CSIPositionEstimator::estimate(
    const float features[ESP32CSIGAINMath::FEATURE_COUNT],
    PositionEstimate &out, uint8_t k) const {
    out = {false, 0, 0, 0, 0, 0};
    if (!features || _count == 0) return false;
    if (k == 0) k = 1;
    if (k > 5) k = 5;
    if (k > _count) k = _count;

    float bestD[5] = {INFINITY, INFINITY, INFINITY, INFINITY, INFINITY};
    uint8_t bestI[5] = {0, 0, 0, 0, 0};
    for (uint8_t n = 0; n < _count; ++n) {
        float d = ESP32CSIGAINMath::normalizedDistance(features, _items[n].features);
        for (uint8_t j = 0; j < k; ++j) {
            if (d < bestD[j]) {
                for (uint8_t m = k - 1; m > j; --m) {
                    bestD[m] = bestD[m - 1];
                    bestI[m] = bestI[m - 1];
                }
                bestD[j] = d;
                bestI[j] = n;
                break;
            }
        }
    }

    float weightSum = 0.0f;
    for (uint8_t j = 0; j < k; ++j) {
        const float w = 1.0f / (0.02f + bestD[j] * bestD[j]);
        const Fingerprint &f = _items[bestI[j]];
        out.x += f.x * w;
        out.y += f.y * w;
        out.z += f.z * w;
        weightSum += w;
    }
    if (weightSum <= 0.0f) return false;
    out.x /= weightSum;
    out.y /= weightSum;
    out.z /= weightSum;
    out.matchScorePercent = 100.0f * expf(-2.0f * bestD[0]);
    if (out.matchScorePercent > 100.0f) out.matchScorePercent = 100.0f;
    out.neighborsUsed = k;
    out.valid = true;
    return true;
}
}
