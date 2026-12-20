#include <WiFi.h>
#include <WebServer.h>
#include <ESP32CSIGAIN.h>

// Replace these values before uploading.
static const char *WIFI_SSID = "YOUR_WIFI_SSID";
static const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

WebServer server(80);
ESP32CSIGAIN csi;

static const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Wi-Fi CSI Monitor</title>
<style>
body{font-family:system-ui,Arial;margin:20px;max-width:900px;background:#101820;color:#eef3f6}section{background:#1d2a35;padding:16px;border-radius:12px;margin:12px 0}h1{font-size:1.35rem}#score{font-size:3rem;font-weight:700}progress{width:100%;height:20px}input{width:75px;padding:7px;margin:3px}button{padding:9px 12px;margin:4px}canvas{width:100%;max-width:540px;background:#0a1118;border:1px solid #53616c}small{color:#b6c2cc}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:10px}
</style></head><body>
<h1>ESP32 Wi-Fi CSI Monitor</h1>
<section><div class="grid"><div>Activity index <div id="score">1%</div><progress id="bar" max="100" value="1"></progress><small>Relative movement index; not a probability.</small></div><div>RSSI <h2 id="rssi">-- dBm</h2></div><div>Channel <h2 id="channel">--</h2></div><div>CSI frames <h2 id="frames">0</h2><small id="drop">Dropped: 0</small></div></div></section>
<section><h3>Calibrate empty-room baseline</h3><button onclick="fetch('/calibrate').then(poll)">Start 100-frame calibration</button><span id="cal">Waiting for CSI</span></section>
<section><h3>Calibrated 2D / 3D fingerprint position</h3><p>Visit a known position, enter its coordinates, then capture a fingerprint. Repeat at several positions. 3D requires samples at different heights.</p>
<label>X <input id="x" type="number" step="0.1" value="0"></label><label>Y <input id="y" type="number" step="0.1" value="0"></label><label>Z <input id="z" type="number" step="0.1" value="0"></label>
<button onclick="capturePoint()">Capture current position</button><button onclick="fetch('/clear').then(poll)">Clear map</button><p id="position">No position estimate</p><canvas id="map" width="540" height="300"></canvas>
</section><section><h3>Subcarrier feature profile</h3><canvas id="features" width="540" height="160"></canvas></section>
<script>
let last=null;const $=id=>document.getElementById(id);
async function poll(){try{const r=await fetch('/api/csi');last=await r.json();$('score').textContent=last.activity_percent+'%';$('bar').value=last.activity_percent;$('rssi').textContent=last.has_frame?last.rssi_dbm+' dBm':'-- dBm';$('channel').textContent=last.has_frame?last.channel:'--';$('frames').textContent=last.received;$('drop').textContent='Dropped: '+last.dropped;$('cal').textContent=last.calibrated?'Baseline ready':`Calibrating ${last.calibration_progress}/${last.calibration_target}`;
if(last.position.valid){$('position').textContent=`Estimated fingerprint location: X ${last.position.x.toFixed(2)}, Y ${last.position.y.toFixed(2)}, Z ${last.position.z.toFixed(2)} | match score ${last.position.match_score_percent.toFixed(1)}%`;}else{$('position').textContent='No position estimate: capture known-location fingerprints first.';}
draw('features',last.features,160);drawMap(last.position);
}catch(e){$('cal').textContent='Waiting for device data';}}
function draw(id,a,h){const c=$(id),g=c.getContext('2d');g.clearRect(0,0,c.width,c.height);if(!a)return;const max=Math.max(1,...a);g.strokeStyle='#7dd3fc';g.lineWidth=2;g.beginPath();a.forEach((v,i)=>{let x=10+i*(c.width-20)/(a.length-1),y=h-10-(v/max)*(h-25);i?g.lineTo(x,y):g.moveTo(x,y)});g.stroke();}
function drawMap(p){const c=$('map'),g=c.getContext('2d');g.clearRect(0,0,c.width,c.height);g.strokeStyle='#435363';g.strokeRect(20,20,c.width-40,c.height-40);if(!p||!p.valid)return;g.fillStyle='#fbbf24';g.beginPath();g.arc(270+p.x*25,150-p.y*25,8,0,Math.PI*2);g.fill();}
async function capturePoint(){const q=new URLSearchParams({x:$('x').value,y:$('y').value,z:$('z').value});await fetch('/capture?'+q);poll();}
poll();setInterval(poll,400);
</script></body></html>
)HTML";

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
  Serial.print("Open http://");
  Serial.println(WiFi.localIP());

  ESP32CSIGAINConfig config;
  config.filterByAccessPoint = true;
  config.calibrationFrames = 100;
  if (!csi.begin(config)) {
    Serial.print("CSI start failed: ");
    Serial.println(csi.lastError());
  } else if (!csi.startRouterPing(50)) {
    Serial.print("Router probe failed: ");
    Serial.println(csi.lastError());
  }

  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html", INDEX_HTML); });
  server.on("/api/csi", HTTP_GET, []() {
    csi.update();
    static char json[4600];
    size_t n = csi.toJson(json, sizeof(json), true);
    if (n) server.send(200, "application/json", json);
    else server.send(500, "application/json", "{\"ok\":false,\"error\":\"JSON buffer too small\"}");
  });
  server.on("/calibrate", HTTP_GET, []() {
    csi.startCalibration(100);
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/capture", HTTP_GET, []() {
    if (!server.hasArg("x") || !server.hasArg("y")) {
      server.send(400, "application/json", "{\"ok\":false,\"error\":\"x and y required\"}");
      return;
    }
    float x = server.arg("x").toFloat();
    float y = server.arg("y").toFloat();
    float z = server.hasArg("z") ? server.arg("z").toFloat() : 0.0f;
    const bool ok = csi.captureFingerprint(x, y, z);
    server.send(ok ? 200 : 409, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"No CSI frame or fingerprint map full\"}");
  });
  server.on("/clear", HTTP_GET, []() {
    csi.clearFingerprints();
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.begin();
}

void loop() {
  csi.update();
  server.handleClient();
  delay(1);
}
