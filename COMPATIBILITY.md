# Compatibility and verification status

| Target | CSI config layout in this release | Current status |
|---|---|---|
| Original ESP32 / ESP32-WROOM | Legacy `lltf_en` configuration | local stub syntax + mock integration passed; Arduino CI and hardware test pending |
| ESP32-S3 | Legacy `lltf_en` configuration | local stub syntax + mock integration passed; Arduino CI and hardware test pending |
| ESP32-C3 | Legacy `lltf_en` configuration | local stub syntax + mock integration passed; Arduino CI and hardware test pending |
| ESP32-C6 | C6 `acquire_csi_*` configuration | local stub syntax + mock integration passed; Arduino CI and hardware test pending |

Framework target: Arduino-ESP32 4.0.0, based on ESP-IDF 6.1.1.

## CSI and gain-control distinction

Espressif's `esp-csi` receive example enables its `CONFIG_GAIN_CONTROL` path for S3, C3, C5, C6 and C61 targets. The example's macro does not include the original ESP32 target. The separate `esp_csi_gain_ctrl` component registry page lists a wider chip target set, but its component build selects a prebuilt library by `${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}/${CONFIG_IDF_TARGET}` when source is absent. A target listed by the registry therefore does not prove a matching archive exists for every IDF version.

This matters for Arduino-ESP32 4.0.0 / ESP-IDF 6.1.1. An older prebuilt archive must not be linked merely because the chip is listed as supported. The first release deliberately does not link an unverified GAIN binary. It provides statistical software normalization only.
