#pragma once
#include "CSIMath.h"
#include <stdint.h>

namespace esp32csi {
struct PositionEstimate {
    bool valid;
    float x;
    float y;
    float z;
    float matchScorePercent; // Similarity score, not a probability.
    uint8_t neighborsUsed;
};

class CSIPositionEstimator {
public:
    static constexpr uint8_t MAX_FINGERPRINTS = 32;
    CSIPositionEstimator();
    void clear();
    bool addFingerprint(float x, float y, float z,
                        const float features[ESP32CSIGAINMath::FEATURE_COUNT]);
    bool estimate(const float features[ESP32CSIGAINMath::FEATURE_COUNT],
                  PositionEstimate &out, uint8_t k = 3) const;
    uint8_t size() const { return _count; }

private:
    struct Fingerprint {
        float x, y, z;
        float features[ESP32CSIGAINMath::FEATURE_COUNT];
    };
    Fingerprint _items[MAX_FINGERPRINTS];
    uint8_t _count;
};
}
