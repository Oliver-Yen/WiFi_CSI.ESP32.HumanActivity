#include <WiFi.h>
#include <ESP32CSIGAIN.h>

// Replace these values before uploading.
static const char *WIFI_SSID = "YOUR_WIFI_SSID";
static const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

ESP32CSIGAIN csi;

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print('.');
  }
  Serial.println();
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  ESP32CSIGAINConfig config;
  config.filterByAccessPoint = true;
  config.calibrationFrames = 100;
  if (!csi.begin(config)) {
    Serial.print("CSI start failed: ");
    Serial.println(csi.lastError());
    return;
  }
  if (!csi.startRouterPing(50)) {
    Serial.print("Router ping did not start: ");
    Serial.println(csi.lastError());
  }
}

void loop() {
  csi.update();
  if (csi.available()) {
    static char json[4600];
    size_t length = csi.toJson(json, sizeof(json), false);
    if (length) Serial.println(json);
  }
  delay(1);
}
