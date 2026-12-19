# ESP32CSIGAIN

ESP32 Wi-Fi CSI 接收、I/Q 解碼、活動指數、JSON 輸出與校正式 2D/3D 指紋定位 Arduino Library。

**目標開發環境：** Arduino-ESP32 4.0.0（基於 ESP-IDF 6.1.1）

**第一版目標晶片：**
- 原版 ESP32（例如 ESP32-WROOM-32）
- ESP32-S3
- ESP32-C3
- ESP32-C6

本專案是使用 Espressif 公開 Wi-Fi CSI API 的獨立 Arduino 函式庫，並非 Espressif 官方維護或發佈的 Library。

## 重要限制

1. **本版沒有內含 Espressif 官方硬體 GAIN 控制元件。** `esp_csi_gain_ctrl` 0.1.5 使用依 ESP-IDF 版本和晶片目標分開編譯的預編譯檔，並非可以直接放進一般 Arduino Library 的跨版本原始碼。你之前遇到的 `6.1/esp32s3/libesp_csi_gain_ctrl.a` 缺檔正是這類相容性問題。本 Library 目前只對活動特徵做軟體統計正規化；它不等同於官方 AGC／FFT gain 補償，也不支援強制硬體 gain。JSON 中的 `activity_model` 會明確標示為 `baseline_stddev`。
2. **1～100 是相對活動指數，不是「活動發生機率」或經校正的真實百分比。** 它代表目前 CSI 振幅特徵相對於基準環境的變化程度。更換路由器、頻道、接收器位置、天線或房間配置後，應重新校正。
3. **單一 ESP32 到路由器的 CSI link 不會直接量出人的絕對 X/Y/Z 座標。** 本版座標輸出採用指紋比對：在已知位置擷取 CSI 特徵並標上座標，之後比對最接近的校正樣本。3D 需要在不同高度收集資料。定位效果依環境而定，`match_score_percent` 不是機率。
4. 指紋資料目前存在 RAM，重開機會消失；v0.1.0 最多保存 32 個位置樣本。
5. CSI callback 在 Wi-Fi task 中執行。本 Library 的 callback 只複製有長度上限的資料到 FreeRTOS queue；解碼、活動計算及 JSON 序列化都在 `update()`／`toJson()` 執行。

## 安裝

1. 將此 GitHub 專案下載為 ZIP。
2. Arduino IDE 選擇 **程式碼 → 匯入程式庫 → 加入 ZIP 程式庫**（不同版本選單文字可能略有差異）。
3. 選擇下載的 ZIP；若程式庫列表沒有更新，重新啟動 Arduino IDE。
4. 安裝／選擇 Arduino-ESP32 **4.0.0**，再選擇支援的 ESP32 開發板。

不需要 ArduinoJson；本 Library 直接產生 JSON。

## 最小使用範例

先由 sketch 連上 Wi-Fi，再呼叫 `begin()`。`begin()` 不負責設定 SSID／密碼，只負責在已連線的 Wi-Fi STA 上啟用 CSI。

```cpp
#include <WiFi.h>
#include <ESP32CSIGAIN.h>

const char *ssid = "YOUR_WIFI_SSID";
const char *password = "YOUR_WIFI_PASSWORD";
ESP32CSIGAIN csi;

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(250);

  ESP32CSIGAINConfig cfg;
  cfg.filterByAccessPoint = true;
  cfg.calibrationFrames = 100;
  if (!csi.begin(cfg)) {
    Serial.println(csi.lastError());
    return;
  }
  // 對預設閘道器持續發 Ping，促使路由器回覆並產生 CSI 封包。
  if (!csi.startRouterPing(50)) Serial.println(csi.lastError());
}

void loop() {
  csi.update();
  if (csi.available()) {
    static char json[4600];
    if (csi.toJson(json, sizeof(json))) Serial.println(json);
  }
  delay(1);
}
```

## API 概覽

| API | 功能 |
|---|---|
| `begin(config)` | 註冊 CSI callback 並啟用 CSI；呼叫前須先連上 Wi-Fi STA。 |
| `startRouterPing(intervalMs)` | Ping Wi-Fi STA 的預設 IPv4 閘道器，產生可供接收 CSI 的回覆封包；最小間隔 20 ms。 |
| `update()` | 讀取 callback queue、解碼 I/Q、更新特徵與活動指數；應在 `loop()` 持續呼叫。 |
| `getLatestFrame(frame)` | 取得最新原始 CSI frame 與封包 metadata。 |
| `getLatestFeatures(float[16])` | 取得 16 組子載波平均振幅特徵。 |
| `startCalibration(frames)` | 使用接下來 N 個 frame 建立新環境基準。 |
| `activityPercent()` | 回傳 1～100 的相對活動指數。 |
| `toJson(buffer, capacity, includeRawIq)` | 輸出目前狀態、來源 MAC、封包 metadata、16 組特徵、統計與座標 JSON；`includeRawIq=true` 時會額外附上原始有號 byte 陣列 `iq`，編碼標記為 `signed_int8_interleaved_q_i`，含原始資料時建議配置至少 4600 bytes。buffer 太小會回傳 0。 |
| `captureFingerprint(x,y,z)` | 將目前 16 維特徵存為一筆已知座標指紋。 |
| `estimatePosition(result,k)` | 使用加權 k-nearest-neighbor 指紋比對，估計最近的校正座標。 |
| `clearFingerprints()` | 清除 RAM 中的定位指紋。 |
| `end()` | 停止 Ping session 並關閉 CSI。 |

### I/Q、振幅與相位解碼

CSI buffer 以有號 byte 儲存，每個子載波占兩個 byte，順序為**虛部 Q 在前、實部 I 在後**。可對原始 frame 使用獨立解碼器：

```cpp
ESP32CSIFrame frame;
ESP32CSIGAINMath::Subcarrier subcarriers[306];
size_t count = 0;
if (csi.getLatestFrame(frame)) {
  ESP32CSIGAINMath::decodeSubcarriers(
      frame.raw, frame.rawLength, frame.firstWordInvalid != 0,
      subcarriers, 306, count);
  // 每個元素具有 I、Q、amplitude 與 phaseRadians。
}
```

當 `firstWordInvalid` 為 true，解碼器會略過最前面的 4 bytes（兩組 I/Q）。目前不支援 ESP32-C5／C61 的 12-bit packed CSI 格式；這兩種晶片不在本版支援列表。

## 活動指數基準校正

1. 將接收器與路由器固定在正式使用的位置。
2. 讓待測房間維持空房或你定義的參考狀態。
3. 啟動接收器，等待 JSON 中 `calibrated` 變成 `true`（預設 100 frames）。
4. 開始活動測試並觀察活動指數。
5. 房間配置或無線設定改變時，重新校正。

演算法會比較 16 組子載波振幅特徵與基準期的平均值／標準差，再將相對偏差平滑成 1～100 的整數。它是啟發式活動指數，不是經驗證的人體活動分類器。

## 2D／3D 指紋定位

WebServer 範例提供 `/capture?x=...&y=...&z=...` 和 `/clear`。

1. 定義座標原點與單位，例如以房間角落為原點、單位採公尺。
2. 在已知位置收集 CSI，將該位置的座標與特徵一起保存成 fingerprint。
3. 在房間內不同位置收集多筆樣本。
4. 若要 3D，需在不同高度收集樣本，並保持 Z 軸定義一致。
5. 有至少一筆 fingerprint 後，`position.valid` 才會變成 true；`x`、`y`、`z` 會使用你採用的座標單位。

這是無線指紋查詢，不是 ToF／AoA 幾何定位或三邊測量。若人員、家具、路由器、接收器位置或 RF 環境和校正時不同，估計結果可能失效。

## 範例

- `examples/CSI_RawMonitor`：將 CSI JSON 輸出到 Serial Monitor。
- `examples/CSI_JSON_WebServer`：啟動簡單狀態頁與 `/api/csi` JSON endpoint（包含原始 Q/I bytes 與 16 組振幅特徵），包含基準校正和手動座標指紋收集。

兩個範例都必須先填入 Wi-Fi SSID 和密碼才能上傳。WebServer 範例沒有加入帳號密碼驗證，僅建議在可信任的區域網路中使用，不要直接暴露到公網。

## 編譯驗證

本機已執行 `tests/run_host_checks.sh`：數學單元測試、四種目標的 stub syntax check，以及接收器 mock 整合／JSON parse 測試均通過。這些 mock 測試只驗證程式邏輯和目標分支，不能取代 ESP-IDF header/library 的真實編譯。Arduino-ESP32 4.0.0 的四板、兩個範例編譯已設定 GitHub Actions，須推送到 GitHub 後才能取得實際 CI 結果。


GitHub Actions workflow 會使用 Arduino-ESP32 4.0.0，對四種目標板編譯兩個範例。Host-side 單元測試涵蓋 I/Q 解碼、特徵擷取、正規化距離與指紋定位演算法。

CI 編譯通過是必要條件，但不能替代 ESP32-WROOM、ESP32-S3、ESP32-C3、ESP32-C6 四種實體板的燒錄與測試。本版不宣稱已完成四種硬體的實測。

## 官方參考資料

- Espressif ESP-CSI：https://github.com/espressif/esp-csi
- Espressif ESP-IDF Wi-Fi CSI 指南：https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/wifi.html#wi-fi-channel-state-information
- Espressif `esp_csi_gain_ctrl` 0.1.5：https://components.espressif.com/components/espressif/esp_csi_gain_ctrl
- Arduino-ESP32 4.0.0（ESP-IDF 6.1.1）：https://github.com/espressif/arduino-esp32/releases/tag/4.0.0

## 授權

Apache-2.0，詳見 `LICENSE`。
