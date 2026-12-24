# Developer Guide / 開發者文件

**Project:** ESP32CSIGAIN  
**Release baseline:** v0.1.0  
**Framework target:** Arduino-ESP32 4.0.0 (based on ESP-IDF 6.1.1)  
**Repository:** https://github.com/Oliver-Yen/WiFi_CSI.ESP32.HumanActivity

---

# 繁體中文

## 1. 專案目的

ESP32CSIGAIN 是一個以 Arduino-ESP32 為使用介面的 Wi-Fi Channel State Information（CSI）接收與分析函式庫。它使用 Espressif 的 Wi-Fi CSI API 擷取無線通道資訊，將原始 I/Q 資料轉換成子載波振幅特徵，並提供：

- CSI frame 接收與 metadata 保存。
- I/Q、振幅與相位解碼。
- 16 維子載波振幅特徵。
- 以環境基準為參考的相對活動指數。
- JSON 輸出。
- 以已知位置樣本建立的實驗性 2D／3D CSI 指紋定位。

本專案不是 Espressif 官方函式庫，也不代表官方硬體 GAIN／AGC 控制功能。

## 2. 支援範圍與版本基準

| 項目 | v0.1.0 設定 |
|---|---|
| Arduino core | Arduino-ESP32 4.0.0 |
| 底層 ESP-IDF | 6.1.1 |
| 原版 ESP32 | 目標支援 |
| ESP32-S3 | 目標支援 |
| ESP32-C3 | 目標支援 |
| ESP32-C6 | 目標支援，使用不同 CSI config 欄位 |
| CSI 最大保存長度 | 612 bytes |
| Callback queue | 8 frames |
| 特徵數量 | 16 |
| 指紋樣本上限 | 32，存在 RAM |

「目標支援」代表程式包含對應晶片分支，不等同於已在每一款實體開發板完成驗證。請參閱 `COMPATIBILITY.md` 的最新驗證狀態。

## 3. 程式碼結構

```text
.
├── src/
│   ├── ESP32CSIGAIN.h
│   ├── ESP32CSIGAIN.cpp
│   ├── CSIMath.h
│   ├── CSIMath.cpp
│   ├── CSIPositionEstimator.h
│   └── CSIPositionEstimator.cpp
├── examples/
│   ├── CSI_RawMonitor/
│   │   └── CSI_RawMonitor.ino
│   └── CSI_JSON_WebServer/
│       └── CSI_JSON_WebServer.ino
├── extras/
│   ├── test_receiver_mock.cpp
│   └── test_signal_math.cpp
├── .github/
│   └── workflows/
│       ├── arduino-lint.yml
│       └── arduino-compatibility.yml
├── library.properties
├── README.md
├── ARCHITECTURE.md
├── COMPATIBILITY.md
└── CHANGELOG.md
```

### 模組職責

| 模組 | 職責 |
|---|---|
| `ESP32CSIGAIN` | Wi-Fi CSI 啟用、callback、佇列、frame 管理、校正、活動指數、Ping 與 JSON |
| `CSIMath` | Q/I 解碼、振幅／相位計算、16 維特徵擷取、距離與活動分數 |
| `CSIPositionEstimator` | 儲存座標指紋並執行加權 k-nearest-neighbor 比對 |
| `CSI_RawMonitor` | 將 CSI 資料輸出至序列埠 |
| `CSI_JSON_WebServer` | HTTP JSON API、狀態頁、基準校正與指紋擷取 |
| `extras/` | 不屬於 Arduino library 編譯目標的輔助測試原始碼 |

Arduino Library 的正式程式碼應放在 `src/`。範例應放在 `examples/`。不要在 Repository 根目錄複製第二份 library source/header，否則容易造成維護分歧或 Library Manager 檢查問題。

## 4. 資料處理流程

```text
Sketch connects Wi-Fi in STA mode
             |
             v
ESP32CSIGAIN::begin()
             |
             v
Configure and enable ESP-IDF Wi-Fi CSI
             |
             v
Wi-Fi task callback
  - optional BSSID filter
  - copy metadata and bounded CSI bytes
  - enqueue frame (queue depth: 8)
             |
             v
ESP32CSIGAIN::update() in loop()
  - dequeue frames
  - decode I/Q
  - calculate subcarrier amplitudes
  - compress into 16 feature bins
  - update baseline/activity score
  - update latest frame
             |
       +-----+------+
       |            |
       v            v
    toJson()   fingerprint estimator
       |            |
       v            v
 HTTP / Serial   estimated X/Y/Z
```

### Callback 設計原則

Espressif CSI callback 在 Wi-Fi task 執行。因此 callback 只做必要工作：

1. 檢查資料指標、長度與接收狀態。
2. 按設定過濾 Access Point BSSID。
3. 將必要 metadata 和最多 612 bytes CSI payload 複製到固定大小結構。
4. 以 non-blocking 方式送入 FreeRTOS queue。

不要在 callback 中執行 JSON 序列化、網路請求、延遲等待、動態配置大型記憶體或完整 DSP 分析。資料處理應放在 Arduino 主迴圈呼叫的 `update()`。

Queue 深度目前為 8。若主迴圈處理速度不足，frame 可能被丟棄；應觀察 `received`、`dropped` 和 `invalid` 統計值，而不是假設每個封包都會被處理。

## 5. CSI 資料格式與數學模組

### 原始 I/Q byte

目前支援的 ESP32、ESP32-S3、ESP32-C3、ESP32-C6 byte-oriented CSI payload 以有號 8-bit 數值交錯保存：

- 每個子載波使用兩個 bytes。
- 第一個 byte 是虛部 Q。
- 第二個 byte 是實部 I。
- 振幅：\(A = \sqrt{I^2 + Q^2}\)
- 相位：\(\phi = \operatorname{atan2}(Q, I)\)

當 `firstWordInvalid` 為 true，解碼器會跳過前兩組 I/Q（4 bytes）。不可將 Q/I 順序顛倒，也不可把 signed byte 當成 unsigned byte。

### 16 維特徵

`extractFeatures()` 將可用子載波平均分配到 16 個 bins，每個 bin 保存其平均振幅。此特徵是壓縮後的訊號描述，不是原始 CSI，也不是人體姿態特徵。

### 活動指數

活動指數使用校正期間每個特徵 bin 的平均值與標準差，計算目前特徵相對於基準的偏差，並平滑成 1～100 的整數。

- 1～100 是相對活動指數，不是活動機率或準確率。
- 它不是經驗證的人體活動分類器。
- 更換 AP、頻道、天線、接收器位置或房間配置後，應重新校正。
- 校正期間應維持一致的參考環境。

### 指紋定位

定位器以 16 維特徵向量作為查詢鍵，與已知座標的樣本計算正規化距離，再使用最多 5 個近鄰的加權結果估計 X/Y/Z。

- 每個 Receiver 最多保存 32 筆樣本。
- 樣本只存在 RAM，重開機即消失。
- 2D 需要在不同平面位置收集樣本。
- 3D 必須在不同高度收集樣本，並一致定義 Z 軸。
- `match_score_percent` 是相似度分數，不是機率。
- 此方法不是 ToF、AoA 或幾何三邊定位。

## 6. 公開 API

| API | 說明 |
|---|---|
| `begin(config)` | 在已啟動並連線的 Wi-Fi STA 上啟用 CSI。 |
| `end()` | 停止 Router Ping、停用 CSI 並釋放 queue。 |
| `update()` | 從 queue 取出 frame 並更新分析結果；應持續在 `loop()` 呼叫。 |
| `available()` | 是否有尚未讀取的新 frame。 |
| `getLatestFrame(frame)` | 複製最新 CSI frame 與 metadata。 |
| `getLatestFeatures(float[16])` | 取得 16 維特徵。 |
| `startCalibration(frames)` | 重新收集指定數量的基準 frame。 |
| `isCalibrated()` | 是否完成基準校正。 |
| `calibrationProgress()` | 已收集的校正 frame 數。 |
| `activityPercent()` | 取得 1～100 相對活動指數。 |
| `startRouterPing(intervalMs)` | 對 Wi-Fi STA 預設 IPv4 gateway 發送 Ping，以產生回覆封包；最小間隔 20 ms。 |
| `stopRouterPing()` | 停止 Ping session。 |
| `captureFingerprint(x,y,z)` | 將目前特徵存成一筆已知座標樣本。 |
| `estimatePosition(result,k)` | 以 k-nearest-neighbor 估計座標。 |
| `clearFingerprints()` | 清除 RAM 中的指紋樣本。 |
| `fingerprintCount()` | 目前指紋筆數。 |
| `getStatistics(out)` | 取得接收、丟棄與無效 frame 統計。 |
| `lastError()` | 取得最近一次錯誤訊息。 |
| `toJson(buffer,capacity,includeRawIq)` | 將狀態序列化為 JSON；成功回傳輸出 byte 數，失敗回傳 0。 |

### 設定結構

`ESP32CSIGAINConfig`（別名為 `esp32csi::Config`）目前包含：

- `filterByAccessPoint`：是否只處理目前連線 AP 的 BSSID，預設 true。
- `accessPointBssid[6]`：指定 BSSID；全 0 時由目前連線 AP 自動取得。
- `calibrationFrames`：初始基準校正 frame 數，預設 100。

`begin()` 不會替使用者設定 SSID 或密碼。Sketch 必須先連線 Wi-Fi，再呼叫 `begin()`。

## 7. 建置與驗證

### Arduino IDE

1. 安裝 Arduino-ESP32 4.0.0。
2. 將 Repository 下載為 ZIP，使用 Arduino IDE 的「加入 ZIP 程式庫」安裝。
3. 開啟 `examples/CSI_RawMonitor/CSI_RawMonitor.ino` 或 `examples/CSI_JSON_WebServer/CSI_JSON_WebServer.ino`。
4. 填入 Wi-Fi SSID 和密碼。
5. 選擇目標 ESP32 開發板並編譯、燒錄。

### Arduino CLI

先安裝 Arduino CLI 與 ESP32 core 4.0.0，再於 Repository 根目錄執行以下編譯命令：

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32s3 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32c3 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32c6 --library . examples/CSI_RawMonitor

arduino-cli compile --fqbn esp32:esp32:esp32 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32s3 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32c3 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32c6 --library . examples/CSI_JSON_WebServer
```

### GitHub Actions

- `arduino-lint.yml`：執行 Arduino Library specification 與 Library Manager submit preflight 檢查。
- `arduino-compatibility.yml`：以 Arduino-ESP32 4.0.0 編譯兩個範例，矩陣涵蓋 ESP32、S3、C3、C6。

CI 編譯成功只表示指定工具鏈下範例可編譯，不代表硬體 CSI 接收、Ping 回覆、活動偵測或定位已在實體裝置驗證。

### 測試資產注意事項

`extras/` 中的兩個 C++ 測試檔是輔助測試資產，不屬於 Arduino library 編譯單元。若要重新啟用 host-side 自動測試，請一併確認測試程式、stub headers 與測試執行腳本的路徑一致；不要只因為測試檔存在就宣稱測試已執行成功。

## 8. 開發與貢獻規範

1. 正式 library source/header 只放在 `src/`。
2. 可直接由使用者開啟的範例放在 `examples/<ExampleName>/`。
3. 不要在根目錄保留重複的 source/header 或範例副本。
4. 非 Arduino library 編譯內容放在 `extras/`，並確認不會被當成正式 library source。
5. 修改 CSI callback 時，維持 callback 短小、非阻塞且避免動態記憶體配置。
6. 修改 CSI config 時，必須分別檢查 ESP32／S3／C3 與 C6 的 IDF 結構差異。
7. 修改 I/Q 解碼時，需保留 signed byte、Q-first 順序及 first-word-invalid 行為。
8. 演算法變更應附上可重現測試，並說明輸入、預期輸出與限制。
9. 更新功能後，同步檢查 README、CHANGELOG 與 COMPATIBILITY。
10. 不可將軟體統計正規化稱為 Espressif 硬體 GAIN／AGC。

## 9. 已知限制與安全事項

- 尚未整合 Espressif 官方 `esp_csi_gain_ctrl` 預編譯元件；目前只有軟體統計正規化。
- 目前 CSI byte 格式不支援 ESP32-C5／C61 的 12-bit packed CSI。
- 指紋最多 32 筆且只存在 RAM。
- 單一 Wi-Fi CSI link 不會直接輸出人的絕對座標。
- WebServer 範例沒有帳號密碼驗證；僅應用於可信任的區域網路，不要直接暴露到公網。
- 不要將 RSSI、活動指數或定位相似度分數解讀成安全警報、人體存在機率或醫療資訊。

## 10. 版本與授權

本文件以 v0.1.0 的程式碼與設定為基準。程式碼依 Repository 中的 Apache-2.0 授權發布；詳細條款請閱讀 `LICENSE`。

---

# English

## 1. Project Overview

ESP32CSIGAIN is an Arduino-ESP32 library for receiving and analyzing Wi-Fi Channel State Information (CSI). It uses Espressif's Wi-Fi CSI APIs to capture channel data, converts raw I/Q samples into subcarrier-amplitude features, and provides:

- CSI frame reception and metadata access.
- I/Q, amplitude, and phase decoding.
- A 16-dimensional subcarrier-amplitude feature vector.
- A baseline-relative activity index.
- JSON serialization.
- Experimental 2D/3D CSI fingerprint positioning based on samples collected at known coordinates.

This is an independent community library. It is not maintained or distributed by Espressif and does not implement Espressif's hardware GAIN/AGC component.

## 2. Supported Targets and Version Baseline

| Item | v0.1.0 configuration |
|---|---|
| Arduino core | Arduino-ESP32 4.0.0 |
| Underlying ESP-IDF | 6.1.1 |
| Original ESP32 | Targeted |
| ESP32-S3 | Targeted |
| ESP32-C3 | Targeted |
| ESP32-C6 | Targeted; uses a different CSI configuration layout |
| Maximum stored CSI payload | 612 bytes |
| Callback queue depth | 8 frames |
| Feature dimensions | 16 |
| Fingerprint capacity | 32 samples in RAM |

A targeted chip means that the source contains a chip-specific implementation branch. It does not mean that every physical board has completed hardware validation. See `COMPATIBILITY.md` for the current verification status.

## 3. Source Layout

```text
.
├── src/
│   ├── ESP32CSIGAIN.h
│   ├── ESP32CSIGAIN.cpp
│   ├── CSIMath.h
│   ├── CSIMath.cpp
│   ├── CSIPositionEstimator.h
│   └── CSIPositionEstimator.cpp
├── examples/
│   ├── CSI_RawMonitor/
│   │   └── CSI_RawMonitor.ino
│   └── CSI_JSON_WebServer/
│       └── CSI_JSON_WebServer.ino
├── extras/
│   ├── test_receiver_mock.cpp
│   └── test_signal_math.cpp
├── .github/
│   └── workflows/
│       ├── arduino-lint.yml
│       └── arduino-compatibility.yml
├── library.properties
├── README.md
├── ARCHITECTURE.md
├── COMPATIBILITY.md
└── CHANGELOG.md
```

### Module Responsibilities

| Module | Responsibility |
|---|---|
| `ESP32CSIGAIN` | Wi-Fi CSI setup, callback, queue, frame management, calibration, activity index, Ping, and JSON |
| `CSIMath` | Q/I decoding, amplitude/phase calculation, 16-bin feature extraction, distance, and activity scoring |
| `CSIPositionEstimator` | Stores coordinate fingerprints and performs weighted k-nearest-neighbor matching |
| `CSI_RawMonitor` | Streams CSI JSON to the serial monitor |
| `CSI_JSON_WebServer` | HTTP JSON endpoint, status page, baseline calibration, and fingerprint capture |
| `extras/` | Auxiliary test sources that are not part of the Arduino library compilation target |

Production library source and headers belong in `src/`. Examples belong in `examples/`. Do not keep duplicate library source/header files at the repository root; duplicates can cause maintenance divergence and Library Manager compliance problems.

## 4. Data Pipeline

```text
Sketch connects Wi-Fi in STA mode
             |
             v
ESP32CSIGAIN::begin()
             |
             v
Configure and enable ESP-IDF Wi-Fi CSI
             |
             v
Wi-Fi task callback
  - optional BSSID filter
  - copy metadata and bounded CSI bytes
  - enqueue frame (queue depth: 8)
             |
             v
ESP32CSIGAIN::update() in loop()
  - dequeue frames
  - decode I/Q
  - calculate subcarrier amplitudes
  - compress into 16 feature bins
  - update baseline/activity score
  - update latest frame
             |
       +-----+------+
       |            |
       v            v
    toJson()   fingerprint estimator
       |            |
       v            v
 HTTP / Serial   estimated X/Y/Z
```

### Callback Design Rules

Espressif's CSI callback runs in the Wi-Fi task. The callback must therefore remain small and predictable:

1. Validate pointers, payload length, and receiver state.
2. Apply the configured Access Point BSSID filter.
3. Copy required metadata and at most 612 bytes of CSI payload into a fixed-size structure.
4. Send the frame to the FreeRTOS queue without blocking.

Do not perform JSON serialization, network requests, blocking delays, large dynamic allocations, or full DSP analysis inside the callback. Perform processing from `update()`, called by the Arduino main loop.

The queue depth is currently 8. Frames may be dropped if the main loop cannot keep up. Monitor the `received`, `dropped`, and `invalid` counters rather than assuming every received packet is processed.

## 5. CSI Format and Signal Processing

### Raw I/Q Bytes

For the supported ESP32, ESP32-S3, ESP32-C3, and ESP32-C6 byte-oriented CSI payloads, samples are stored as interleaved signed 8-bit values:

- Each subcarrier uses two bytes.
- The first byte is the imaginary component Q.
- The second byte is the real component I.
- Amplitude: \(A = \sqrt{I^2 + Q^2}\)
- Phase: \(\phi = \operatorname{atan2}(Q, I)\)

When `firstWordInvalid` is true, the decoder skips the first two I/Q pairs (4 bytes). Do not reverse the Q/I order or interpret signed bytes as unsigned values.

### 16-Dimensional Features

`extractFeatures()` divides the usable subcarriers into 16 bins and stores the mean amplitude of each bin. This is a compressed signal representation, not raw CSI and not a human-pose feature set.

### Activity Index

The activity index uses the per-bin means and standard deviations collected during calibration. It measures deviation from that baseline and smooths the result into an integer from 1 to 100.

- The 1–100 value is a relative activity index, not a probability or accuracy percentage.
- It is not a validated human-activity classifier.
- Recalibrate after changing the AP, channel, antenna, receiver position, or room layout.
- Keep the reference environment consistent during calibration.

### Fingerprint Positioning

The estimator treats a 16-dimensional feature vector as a query, calculates normalized distances to samples recorded at known coordinates, and estimates X/Y/Z using a weighted result from up to five nearest neighbors.

- Each Receiver stores at most 32 samples.
- Samples are stored in RAM and are lost after reboot.
- 2D positioning requires samples from multiple positions on the target plane.
- 3D positioning requires samples at different heights and a consistent Z-axis definition.
- `match_score_percent` is a similarity score, not a probability.
- This method is not time-of-flight (ToF), angle-of-arrival (AoA), or geometric multilateration.

## 6. Public API

| API | Description |
|---|---|
| `begin(config)` | Enables CSI on an already started and connected Wi-Fi STA interface. |
| `end()` | Stops Router Ping, disables CSI, and releases the queue. |
| `update()` | Dequeues frames and updates analysis results; call continuously from `loop()`. |
| `available()` | Indicates whether a new frame is available. |
| `getLatestFrame(frame)` | Copies the latest CSI frame and metadata. |
| `getLatestFeatures(float[16])` | Copies the 16-dimensional feature vector. |
| `startCalibration(frames)` | Collects a new baseline using the requested number of frames. |
| `isCalibrated()` | Reports whether baseline calibration is complete. |
| `calibrationProgress()` | Returns the number of calibration frames collected. |
| `activityPercent()` | Returns the 1–100 relative activity index. |
| `startRouterPing(intervalMs)` | Pings the Wi-Fi STA default IPv4 gateway to generate reply packets; minimum interval is 20 ms. |
| `stopRouterPing()` | Stops the Ping session. |
| `captureFingerprint(x,y,z)` | Stores the current feature vector with a known coordinate. |
| `estimatePosition(result,k)` | Estimates coordinates using k-nearest-neighbor matching. |
| `clearFingerprints()` | Clears fingerprints stored in RAM. |
| `fingerprintCount()` | Returns the current fingerprint count. |
| `getStatistics(out)` | Returns received, dropped, and invalid frame counters. |
| `lastError()` | Returns the most recent error message. |
| `toJson(buffer,capacity,includeRawIq)` | Serializes the current state as JSON; returns the output byte count on success or 0 on failure. |

### Configuration Structure

`ESP32CSIGAINConfig` (an alias of `esp32csi::Config`) currently contains:

- `filterByAccessPoint`: process only frames from the connected AP BSSID; defaults to true.
- `accessPointBssid[6]`: explicit BSSID; when all bytes are zero, the connected AP BSSID is read automatically.
- `calibrationFrames`: number of frames used for initial baseline calibration; defaults to 100.

`begin()` does not configure the SSID or password. The sketch must connect to Wi-Fi before calling it.

## 7. Build and Verification

### Arduino IDE

1. Install Arduino-ESP32 4.0.0.
2. Download this repository as a ZIP and install it through Arduino IDE's **Add .ZIP Library** command.
3. Open either `examples/CSI_RawMonitor/CSI_RawMonitor.ino` or `examples/CSI_JSON_WebServer/CSI_JSON_WebServer.ino`.
4. Enter the Wi-Fi SSID and password.
5. Select the target ESP32 board, then compile and upload.

### Arduino CLI

Install Arduino CLI and ESP32 core 4.0.0, then run the following commands from the repository root:

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32s3 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32c3 --library . examples/CSI_RawMonitor
arduino-cli compile --fqbn esp32:esp32:esp32c6 --library . examples/CSI_RawMonitor

arduino-cli compile --fqbn esp32:esp32:esp32 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32s3 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32c3 --library . examples/CSI_JSON_WebServer
arduino-cli compile --fqbn esp32:esp32:esp32c6 --library . examples/CSI_JSON_WebServer
```

### GitHub Actions

- `arduino-lint.yml`: runs Arduino Library specification and Library Manager submission preflight checks.
- `arduino-compatibility.yml`: compiles both examples using Arduino-ESP32 4.0.0 across ESP32, S3, C3, and C6 targets.

A successful CI compile only proves that the examples compile with the selected toolchain. It does not prove that CSI reception, router replies, activity detection, or positioning have been validated on physical hardware.

### Test Asset Note

The two C++ files under `extras/` are auxiliary test assets and are not Arduino library compilation units. To re-enable automated host-side tests, verify that the test programs, stub headers, and test runner paths are consistent. Do not claim that tests have passed merely because test source files are present.

## 8. Development and Contribution Guidelines

1. Keep production library source and headers in `src/` only.
2. Put user-facing examples in `examples/<ExampleName>/`.
3. Do not keep duplicate source/header files or example copies at the repository root.
4. Put non-library build assets in `extras/` and ensure they are not treated as production library source.
5. Keep the CSI callback short, non-blocking, and free of dynamic memory allocation when modifying it.
6. When changing CSI configuration, check the IDF structure differences between ESP32/S3/C3 and C6 separately.
7. When changing I/Q decoding, preserve signed-byte handling, Q-first ordering, and first-word-invalid behavior.
8. Include reproducible tests for algorithm changes, documenting inputs, expected outputs, and limitations.
9. Review README, CHANGELOG, and COMPATIBILITY whenever behavior changes.
10. Do not describe software statistical normalization as Espressif hardware GAIN/AGC.

## 9. Known Limitations and Security Notes

- Espressif's official `esp_csi_gain_ctrl` prebuilt component is not integrated; only software statistical normalization is provided.
- The current byte-oriented decoder does not support the 12-bit packed CSI format used by ESP32-C5/C61.
- Fingerprints are limited to 32 samples and stored only in RAM.
- A single Wi-Fi CSI link does not directly provide a person's absolute coordinates.
- The WebServer example has no authentication. Use it only on a trusted local network; do not expose it directly to the public internet.
- Do not interpret RSSI, the activity index, or the positioning similarity score as a security alarm, probability of human presence, or medical information.

## 10. Version and License

This document describes the v0.1.0 source and configuration baseline. The code is distributed under the Apache-2.0 license; see `LICENSE` for the full terms.
