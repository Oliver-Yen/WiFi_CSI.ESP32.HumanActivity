# Changelog

## 0.1.0 - 2026-12-19

- Initial Arduino library structure for original ESP32, ESP32-S3, ESP32-C3 and ESP32-C6.
- Router-triggered CSI capture through the ESP-IDF Wi-Fi CSI and Ping APIs.
- Bounded callback-to-loop queue, Q/I byte decoding, amplitude/phase helpers and 16-bin features.
- Baseline-relative 1..100 activity index.
- JSON serialization and a WebServer example with raw CSI byte output.
- Experimental 2D/3D CSI fingerprint estimator using known-coordinate samples.
- Host unit tests, mocked receiver integration tests, target-branch syntax checks and Arduino CI workflow.
- Official Espressif hardware GAIN binary intentionally not linked because a verified IDF 6.1.1 binary for all four Arduino targets was not available during this release.
