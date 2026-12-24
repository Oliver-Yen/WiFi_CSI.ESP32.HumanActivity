#include "../src/CSIMath.h"
#include "../src/CSIPositionEstimator.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main() {
    int8_t iq[64] = {};
    for (int n = 0; n < 32; ++n) {
        iq[n * 2] = 0;      // Q / imaginary
        iq[n * 2 + 1] = 10; // I / real
    }
    ESP32CSIGAINMath::Subcarrier decoded[32];
    size_t written = 0;
    assert(ESP32CSIGAINMath::decodeSubcarriers(iq, sizeof(iq), false,
                                               decoded, 32, written));
    assert(written == 32);
    assert(fabsf(decoded[0].amplitude - 10.0f) < 0.001f);
    assert(fabsf(decoded[0].phaseRadians) < 0.001f);
    assert(ESP32CSIGAINMath::decodeSubcarriers(iq, sizeof(iq), true,
                                               decoded, 30, written));
    assert(written == 30); // first_word_invalid means first 4 bytes = 2 I/Q pairs

    float features[ESP32CSIGAINMath::FEATURE_COUNT];
    assert(ESP32CSIGAINMath::extractFeatures(iq, sizeof(iq), false, features));
    int8_t allZero[16] = {};
    assert(!ESP32CSIGAINMath::extractFeatures(allZero, sizeof(allZero), false, features));
    float invalidFirstFeatures[ESP32CSIGAINMath::FEATURE_COUNT];
    assert(ESP32CSIGAINMath::extractFeatures(iq, sizeof(iq), true, invalidFirstFeatures));
    for (size_t i = 0; i < ESP32CSIGAINMath::FEATURE_COUNT; ++i)
        assert(fabsf(features[i] - 10.0f) < 0.001f);

    float scaled[ESP32CSIGAINMath::FEATURE_COUNT];
    for (size_t i = 0; i < ESP32CSIGAINMath::FEATURE_COUNT; ++i) scaled[i] = 20.0f;
    assert(ESP32CSIGAINMath::normalizedDistance(features, scaled) < 0.001f);

    float stddev[ESP32CSIGAINMath::FEATURE_COUNT];
    for (size_t i = 0; i < ESP32CSIGAINMath::FEATURE_COUNT; ++i) stddev[i] = 1.0f;
    assert(ESP32CSIGAINMath::activityScore(features, features, stddev) == 1);

    esp32csi::CSIPositionEstimator position;
    float fA[ESP32CSIGAINMath::FEATURE_COUNT];
    float fB[ESP32CSIGAINMath::FEATURE_COUNT];
    for (size_t i = 0; i < ESP32CSIGAINMath::FEATURE_COUNT; ++i) {
        fA[i] = 10.0f + static_cast<float>(i);
        fB[i] = 40.0f + static_cast<float>(i * 3);
    }
    assert(position.addFingerprint(1, 2, 0, fA));
    assert(position.addFingerprint(8, 9, 2.5f, fB));
    esp32csi::PositionEstimate estimate;
    assert(position.estimate(fA, estimate, 1));
    assert(estimate.valid);
    assert(fabsf(estimate.x - 1.0f) < 0.001f);
    assert(fabsf(estimate.y - 2.0f) < 0.001f);
    assert(fabsf(estimate.z) < 0.001f);

    puts("ESP32CSIGAIN host math tests: PASS");
    return 0;
}
