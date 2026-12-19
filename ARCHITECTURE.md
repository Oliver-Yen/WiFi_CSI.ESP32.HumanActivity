# Architecture

```text
Wi-Fi STA (managed by the sketch)
        |
        v
esp_wifi_set_csi_config / esp_wifi_set_csi_rx_cb / esp_wifi_set_csi
        |
        v
Wi-Fi task callback
  - optional AP-BSSID filter
  - copy rx metadata + bounded CSI bytes to FreeRTOS queue
  - no JSON, no floating point feature analysis
        |
        v
Receiver::update() in Arduino loop
  - dequeue frames
  - parse signed I/Q pairs
  - compute per-subcarrier amplitude/phase on demand
  - compress amplitudes to 16 feature bins
  - baseline mean/stddev and smoothed 1..100 activity index
  - optional fingerprint coordinate estimate
        |
        +--> Receiver::toJson() --> WebServer / HTTP client
        +--> getLatestFrame() --> caller's own DSP / storage
```

`startRouterPing()` uses the IDF ping socket API against the Wi-Fi station's default IPv4 gateway. The router example in Espressif's ESP-CSI repository follows the same packet-generation principle: send ping traffic to the router, then process CSI from the returned frames.

## Why the callback is intentionally small

Espressif documents that the CSI callback runs in the Wi-Fi task and that lengthy callback work should be avoided. This implementation therefore copies a bounded frame into a queue and performs all calculations later from `loop()`.

## Position model

The coordinate model is a feature-space nearest-neighbor estimator. It stores up to 32 known (x,y,z, feature-vector) tuples and computes a gain-normalized feature distance at query time. It does not perform time-of-flight, angle-of-arrival, or geometric multilateration.
