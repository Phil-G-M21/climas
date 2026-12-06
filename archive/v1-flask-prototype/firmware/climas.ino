/*
 * CLIMAS Firmware v2.0
 * Indoor Climate + Gas Safety Monitor
 *
 * NEW IN v2:
 *   — First-boot captive portal (no re-flashing for WiFi setup)
 *   — NVS persistent storage for WiFi, location, API keys
 *   — Backend API push every 30 s (readings + alarm state)
 *   — Device pairing via 6-digit code shown on OLED
 *   — Long-press button (5 s) for factory reset
 *
 * HARDWARE:
 *   ESP32 DevKit V1
 *   SH1106 128×64 OLED  — SDA=21, SCL=22
 *   DHT11               — GPIO 4
 *   MQ-9 gas sensor     — GPIO 34 (ADC)
 *   Buzzer              — GPIO 26
 *   LED                 — GPIO 27
 *   Button              — GPIO 25 (INPUT_PULLUP)
 *
 * REQUIRED LIBRARIES (Arduino Library Manager):
 *   U8g2 by olikraus
 *   DHT sensor library by Adafruit
 *   ArduinoJson by bblanchon
 *   (Wire, WiFi, HTTPClient, Preferences, WebServer, DNSServer — all built-in ESP32)
 */

// ──────────────────────────────────────────────
//  ONLY thing to change before first flash:
// ──────────────────────────────────────────────
#define BACKEND_URL "https://your-climas-backend.onrender.com"
//  ↑ Set this to your deployed Flask backend URL.
//    Everything else (WiFi, location, OWM key) is set
//    via the captive portal on first power-on.

// ──────────────────────────────────────────────
//  INCLUDES
// ──────────────────────────────────────────────
#include <Wire.h>
#include <U8g2lib.h>
#include <DHT.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_random.h>

// ──────────────────────────────────────────────
//  PINS
// ──────────────────────────────────────────────
#define DHTPIN     4
#define DHTTYPE    DHT11
#define MQ9PIN     34
#define BUZZER     26
#define LED_PIN    27
#define BUTTON     25

// ──────────────────────────────────────────────
//  TIMING (milliseconds)
// ──────────────────────────────────────────────
#define DISPLAY_INTERVAL   400UL
#define SCREEN_INTERVAL   6000UL
#define DHT_INTERVAL      2000UL
#define GAS_INTERVAL       200UL
#define API_INTERVAL     15000UL
#define WIFI_RETRY        5000UL
#define BUZZER_INTERVAL    400UL
#define ALERT_FRAME_STEP   260UL
#define PUSH_INTERVAL    30000UL   // push readings every 30 s
#define LONG_PRESS        5000UL   // hold button 5 s = factory reset

// MQ-9 ADC threshold (12-bit = 0–4095).
// Run in clean air, note baseline, then set ~3× baseline.
const int MQ9_THRESHOLD = 900;

// ──────────────────────────────────────────────
//  OBJECTS
// ──────────────────────────────────────────────
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
DHT          dht(DHTPIN, DHTTYPE);
Preferences  prefs;
WebServer    apServer(80);
DNSServer    dnsServer;

// ──────────────────────────────────────────────
//  DEVICE IDENTITY (permanent)
// ──────────────────────────────────────────────
String DEVICE_ID;       // e.g. "CLIMASA4F2C8" — derived from MAC
String DEVICE_SECRET;   // 16-char hex, generated once, stored in NVS
String PAIRING_CODE;    // 6 digits shown on OLED; user types on website
bool   isPaired = false;

// ──────────────────────────────────────────────
//  CONFIG (loaded from NVS, set via captive portal)
// ──────────────────────────────────────────────
String cfg_ssid;
String cfg_pass;
String cfg_location;    // city name for OpenWeatherMap, e.g. "Accra"
String cfg_owm_key;     // OpenWeatherMap API key
String cfg_backend;     // overrides BACKEND_URL constant

// ──────────────────────────────────────────────
//  MODE
// ──────────────────────────────────────────────
bool setupMode = false;

// ──────────────────────────────────────────────
//  SENSOR STATE
// ──────────────────────────────────────────────
float  localTemp = 0.0f;
float  localHum  = 0.0f;
int    mq9Value  = 0;
bool   gasAlarm  = false;

// ──────────────────────────────────────────────
//  WEATHER (OpenWeatherMap)
// ──────────────────────────────────────────────
float  apiTemp    = 0.0f;
int    apiHum     = 0;
float  apiWind    = 0.0f;
String apiWeather = "---";
bool   apiLoaded  = false;

// ──────────────────────────────────────────────
//  DISPLAY STATE
// ──────────────────────────────────────────────
uint8_t  currentPage  = 0;
bool     mq9Enabled   = true;
bool     inAlert      = false;
uint8_t  alertFrame   = 0;
bool     buzzerState  = false;

// ──────────────────────────────────────────────
//  BUTTON STATE
// ──────────────────────────────────────────────
bool          buttonState      = HIGH;
bool          lastButtonState  = HIGH;
unsigned long lastDebounceTime = 0;
unsigned long buttonPressStart = 0;
bool          longPressHandled = false;
const unsigned long debounceDelay = 50;

// ──────────────────────────────────────────────
//  TIMERS
// ──────────────────────────────────────────────
unsigned long tDisplay = 0, tScreen = 0, tDHT    = 0;
unsigned long tGas     = 0, tApi    = 0, tWiFi   = 0;
unsigned long tBuzzer  = 0, tAlert  = 0, tPush   = 0;

// ══════════════════════════════════════════════
//  CAPTIVE PORTAL HTML
//  Embedded as C++ raw string literals so the
//  user never needs to host a file — it's all
//  served from the ESP32 itself.
// ══════════════════════════════════════════════
const char* SETUP_HTML = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>CLIMAS Setup</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,sans-serif;background:#f4efe3;min-height:100vh;
     display:flex;align-items:center;justify-content:center;padding:20px}
.card{background:#fff;border-radius:12px;padding:32px 28px;max-width:440px;
      width:100%;box-shadow:0 4px 24px rgba(0,0,0,.1)}
h1{font-size:24px;color:#1a3b2d;margin-bottom:4px}
.sub{font-size:14px;color:#888;margin-bottom:24px}
.id-box{background:#f0ede4;border-radius:8px;padding:16px;margin-bottom:28px;
        font-family:monospace}
.id-label{font-size:11px;text-transform:uppercase;letter-spacing:.08em;
           color:#888;margin-bottom:6px}
.id-value{font-size:20px;font-weight:700;color:#1a1a18;letter-spacing:4px}
.code-hint{font-size:12px;color:#999;margin-top:8px}
label{display:block;font-size:12px;font-weight:600;text-transform:uppercase;
      letter-spacing:.06em;color:#666;margin-bottom:6px;margin-top:18px}
input,select{width:100%;padding:13px 14px;border:1.5px solid #ddd;border-radius:8px;
             font-size:15px;outline:none;background:#fff}
input:focus,select:focus{border-color:#1a3b2d}
.hint{font-size:12px;color:#aaa;margin-top:4px}
button{width:100%;padding:15px;background:#1a3b2d;color:#fff;border:none;
       border-radius:8px;font-size:16px;font-weight:600;cursor:pointer;
       margin-top:24px;letter-spacing:.02em}
button:active{background:#0e2219}
.footer{font-size:12px;color:#bbb;text-align:center;margin-top:16px;line-height:1.6}
</style>
</head>
<body>
<div class="card">
  <h1>CLIMAS Setup</h1>
  <p class="sub">One-time WiFi &amp; location configuration</p>

  <div class="id-box">
    <div class="id-label">Your Device ID</div>
    <div class="id-value">__DEVICE_ID__</div>
    <div class="id-label" style="margin-top:14px">Pairing Code — write this down</div>
    <div class="id-value" style="color:#c0431c;letter-spacing:6px">__PAIRING_CODE__</div>
    <div class="code-hint">You will enter this code on climas.live after preordering.</div>
  </div>

  <form method="POST" action="/save">
    <label>WiFi Network Name (SSID)</label>
    <input name="ssid" placeholder="Your home or office WiFi name" required autocomplete="off">

    <label>WiFi Password</label>
    <input name="pass" type="password" placeholder="Leave blank if open network" autocomplete="off">

    <label>Your Location (City)</label>
    <input name="location" placeholder="Accra" value="Accra">
    <div class="hint">Used for outdoor weather on the device and dashboard.</div>

    <label>OpenWeatherMap API Key</label>
    <input name="owm_key" placeholder="Paste your free OWM key (openweathermap.org)">
    <div class="hint">Free account at openweathermap.org → API keys.</div>

    <button type="submit">Save &amp; Connect &#8594;</button>
  </form>

  <p class="footer">
    After saving, this hotspot disappears automatically.<br>
    Your phone reconnects to your home WiFi.
  </p>
</div>
</body>
</html>
)rawhtml";

const char* SAVED_HTML = R"rawhtml(
<!DOCTYPE html>
<html>
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>CLIMAS – Saved</title>
<style>
body{font-family:-apple-system,sans-serif;background:#f4efe3;display:flex;
     align-items:center;justify-content:center;min-height:100vh;padding:20px}
.card{background:#fff;border-radius:12px;padding:40px 32px;max-width:440px;
      width:100%;text-align:center;box-shadow:0 4px 24px rgba(0,0,0,.1)}
.check{width:64px;height:64px;border-radius:50%;background:#2a7a3c;
       display:flex;align-items:center;justify-content:center;
       margin:0 auto 24px;font-size:32px}
h1{color:#1a3b2d;margin-bottom:12px;font-size:22px}
p{color:#666;font-size:15px;line-height:1.65}
strong{color:#1a1a18}
</style>
</head>
<body>
<div class="card">
  <div class="check">&#10003;</div>
  <h1>Saved!</h1>
  <p>
    Your CLIMAS is connecting to WiFi and will restart in a moment.
    This hotspot will disappear automatically.<br><br>
    Open <strong>climas.live</strong>, sign in, and enter your
    <strong>6-digit pairing code</strong> to activate your device
    and start seeing live readings.
  </p>
</div>
</body>
</html>
)rawhtml";

// ══════════════════════════════════════════════
//  HELPER — 6-char MAC suffix
// ══════════════════════════════════════════════
String shortMac() {
  String mac = WiFi.macAddress();
  mac.replace(":", "");
  return mac.substring(6);
}

// ══════════════════════════════════════════════
//  HELPER — random lowercase hex string
// ══════════════════════════════════════════════
String randomHex(int len) {
  String s = "";
  for (int i = 0; i < len; i++) {
    s += String(esp_random() & 0xF, HEX);
  }
  return s;
}

// ──────────────────────────────────────────────
//  FORWARD DECLARATIONS
// ──────────────────────────────────────────────
void startSetupMode();
void connectToWiFi();
void loadConfig();
void saveConfig(String, String, String, String);
void factoryReset();
void claimDevice();
void pushReading();
void checkWiFi();
void taskDHT();
void taskGas();
void taskWeather();
void handleButton();
void handleBuzzer();
void taskDisplay();
void drawCurrentPage();
void drawHomePage();
void drawWeatherPage();
void drawGasPage();
void drawAlertAnim();
void drawSetupScreen();
void drawPageDots(uint8_t);
void centerText(const char*, int);
void showTypingBootScreen();
void showAnimatedBootScreen();


// ══════════════════════════════════════════════
//  SETUP
// ══════════════════════════════════════════════
void setup() {
  Serial.begin(115200);

  pinMode(BUZZER,  OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUTTON,  INPUT_PULLUP);
  analogReadResolution(12);

  Wire.begin(21, 22);
  u8g2.begin();
  dht.begin();

  // Boot animations
  showTypingBootScreen();
  showAnimatedBootScreen();

  // NVS — must init with WIFI_STA first to get MAC
  WiFi.mode(WIFI_STA);
  prefs.begin("climas", false);

  // Build device ID from MAC (permanent identifier)
  DEVICE_ID = "CLIMAS" + shortMac().toUpperCase();

  // Generate device secret once, store in NVS forever
  DEVICE_SECRET = prefs.getString("secret", "");
  if (DEVICE_SECRET.length() < 16) {
    DEVICE_SECRET = randomHex(16);
    prefs.putString("secret", DEVICE_SECRET);
  }

  // Load persisted config
  loadConfig();

  // Check if this device has been paired before
  isPaired = prefs.getBool("paired", false);

  // Load or generate pairing code
  PAIRING_CODE = prefs.getString("pcode", "");
  if (PAIRING_CODE.length() == 0) {
    PAIRING_CODE = String((esp_random() % 900000) + 100000);
    prefs.putString("pcode", PAIRING_CODE);
  }

  Serial.println("\n──────────────────────────");
  Serial.println(" CLIMAS v2.0");
  Serial.println(" Device ID:     " + DEVICE_ID);
  Serial.println(" Pairing code:  " + PAIRING_CODE);
  Serial.println(" Paired:        " + String(isPaired ? "yes" : "no"));
  Serial.println(" Saved SSID:    " + cfg_ssid);
  Serial.println("──────────────────────────\n");

  if (cfg_ssid.length() == 0) {
    // First boot (or after factory reset): launch captive portal
    startSetupMode();
  } else {
    // Normal boot: connect with saved credentials
    connectToWiFi();
  }

  // Seed timers
  unsigned long now = millis();
  tDisplay = now; tScreen = now;
  tDHT     = now; tGas    = now;
  tApi     = now - API_INTERVAL + 5000UL;   // first weather fetch in 5 s
  tWiFi    = now; tBuzzer = now; tPush = now;

  // First sensor reads
  taskDHT();
  taskGas();
}


// ══════════════════════════════════════════════
//  MAIN LOOP — zero blocking here (only boot)
// ══════════════════════════════════════════════
void loop() {
  // ── SETUP MODE: serve captive portal ──────
  if (setupMode) {
    dnsServer.processNextRequest();
    apServer.handleClient();
    handleButton();                    // still handle long-press for reset
    if (millis() - tDisplay >= 800UL) {
      drawSetupScreen();
      tDisplay = millis();
    }
    return;
  }

  // ── NORMAL OPERATION ─────────────────────
  unsigned long now = millis();

  checkWiFi();
  handleButton();

  if (now - tDHT >= DHT_INTERVAL)  { taskDHT(); tDHT = now; }
  if (now - tGas >= GAS_INTERVAL)  { taskGas(); tGas = now; }

  if (WiFi.status() == WL_CONNECTED) {
    if (now - tApi  >= API_INTERVAL)  { taskWeather(); tApi  = millis(); }
    if (now - tPush >= PUSH_INTERVAL) { pushReading();  tPush = millis(); }
  }

  handleBuzzer();

  if (now - tDisplay >= DISPLAY_INTERVAL) {
    tDisplay = now;
    taskDisplay();
  }
}


// ══════════════════════════════════════════════
//  SETUP MODE — AP + captive portal
// ══════════════════════════════════════════════
void startSetupMode() {
  setupMode = true;

  Serial.println("[SETUP] Starting AP mode: " + DEVICE_ID);

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(DEVICE_ID.c_str());   // no password — user needs to be able to connect
  delay(250);

  // DNS: redirect every domain → ESP32 IP (captive portal magic)
  dnsServer.start(53, "*", WiFi.softAPIP());

  // ── Web routes ──
  // Main setup page
  apServer.on("/", HTTP_GET, []() {
    String page = String(SETUP_HTML);
    page.replace("__DEVICE_ID__", DEVICE_ID);
    page.replace("__PAIRING_CODE__", PAIRING_CODE);
    apServer.send(200, "text/html", page);
  });

  // Handle form POST
  apServer.on("/save", HTTP_POST, []() {
    String ssid = apServer.arg("ssid");
    String pass = apServer.arg("pass");
    String loc  = apServer.arg("location");
    String owm  = apServer.arg("owm_key");

    if (ssid.length() == 0) {
      apServer.send(400, "text/plain", "WiFi name is required.");
      return;
    }

    saveConfig(ssid, pass, loc, owm);
    apServer.send(200, "text/html", SAVED_HTML);

    delay(2000);
    ESP.restart();
  });

  // Captive portal detection — iOS, Android, Windows all probe different paths
  // Redirect them all to the setup page so the "sign in to network" popup appears
  apServer.onNotFound([]() {
    apServer.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/");
    apServer.send(302, "text/plain", "");
  });

  apServer.begin();

  Serial.println("[SETUP] AP IP: " + WiFi.softAPIP().toString());
}

// OLED screen shown while in setup mode
void drawSetupScreen() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);

  u8g2.drawBox(0, 0, 128, 14);
  u8g2.setDrawColor(0);
  centerText("SETUP MODE", 11);
  u8g2.setDrawColor(1);

  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(2, 26, "Connect phone to:");
  u8g2.setFont(u8g2_font_6x12_tf);
  String apName = DEVICE_ID;
  u8g2.drawStr(2, 38, apName.c_str());

  u8g2.drawHLine(0, 43, 128);
  u8g2.setFont(u8g2_font_5x7_tf);
  u8g2.drawStr(2, 53, "Pairing code:");
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawStr(2, 63, PAIRING_CODE.c_str());

  u8g2.sendBuffer();
}


// ══════════════════════════════════════════════
//  WIFI — normal mode connect + watchdog
// ══════════════════════════════════════════════
void connectToWiFi() {
  Serial.println("[WiFi] Connecting to: " + cfg_ssid);

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  centerText("Connecting...", 26);
  centerText(cfg_ssid.c_str(), 42);
  u8g2.sendBuffer();

  WiFi.mode(WIFI_STA);
  WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000UL) {
    delay(200);
  }

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[WiFi] Connected: " + WiFi.localIP().toString());
    centerText("WiFi Connected!", 24);
    centerText(WiFi.localIP().toString().c_str(), 40);
    // Announce device to backend (non-blocking attempt)
    delay(800);
    claimDevice();
  } else {
    Serial.println("[WiFi] Failed. Offline mode.");
    centerText("WiFi Failed.", 24);
    centerText("Offline mode.", 40);
  }
  u8g2.sendBuffer();
  delay(1400);
}

void checkWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - tWiFi < WIFI_RETRY) return;
  tWiFi = millis();
  Serial.println("[WiFi] Reconnecting...");
  WiFi.disconnect();
  WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str());
}


// ══════════════════════════════════════════════
//  NVS HELPERS
// ══════════════════════════════════════════════
void loadConfig() {
  cfg_ssid     = prefs.getString("ssid",    "");
  cfg_pass     = prefs.getString("pass",    "");
  cfg_location = prefs.getString("loc",     "Accra");
  cfg_owm_key  = prefs.getString("owm_key", "");
  cfg_backend  = prefs.getString("backend", BACKEND_URL);
}

void saveConfig(String ssid, String pass, String loc, String owm) {
  prefs.putString("ssid",    ssid);
  prefs.putString("pass",    pass);
  prefs.putString("loc",     loc.length() > 0 ? loc : "Accra");
  prefs.putString("owm_key", owm);
  loadConfig();
  Serial.println("[NVS] Saved. SSID=" + ssid + " Loc=" + loc);
}

void factoryReset() {
  Serial.println("[RESET] Clearing NVS and restarting...");

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  centerText("Factory Reset", 26);
  centerText("Restarting...", 42);
  u8g2.sendBuffer();

  prefs.clear();
  delay(1500);
  ESP.restart();
}


// ══════════════════════════════════════════════
//  BACKEND — announce device on connect
// ══════════════════════════════════════════════
void claimDevice() {
  HTTPClient http;
  http.setTimeout(8000);
  http.setInsecure();   // allow self-signed certs; remove once you add CA cert

  String url = cfg_backend + "/api/devices/register";
  http.begin(url);
  http.addHeader("Content-Type", "application/json");

  // Send device identity + pairing code so backend can match when user enters code
  String body = String("{") +
    "\"device_id\":\"" + DEVICE_ID + "\"," +
    "\"device_secret\":\"" + DEVICE_SECRET + "\"," +
    "\"pairing_code\":\"" + PAIRING_CODE + "\"," +
    "\"location\":\"" + cfg_location + "\"" +
    "}";

  int code = http.POST(body);
  Serial.printf("[API] Register: %d\n", code);

  if (code == 200 || code == 201) {
    String resp = http.getString();
    // If backend says paired:true, mark locally
    if (resp.indexOf("\"paired\":true") >= 0) {
      isPaired = true;
      prefs.putBool("paired", true);
      Serial.println("[API] Device is paired to an account.");
    }
  }
  http.end();
}


// ══════════════════════════════════════════════
//  BACKEND — push readings every 30 s
// ══════════════════════════════════════════════
void pushReading() {
  // If not yet paired, still call register so backend has a fresh pairing code
  if (!isPaired) {
    claimDevice();
    return;
  }

  HTTPClient http;
  http.setTimeout(6000);
  http.setInsecure();

  String url = cfg_backend + "/api/readings";
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Id",     DEVICE_ID);
  http.addHeader("X-Device-Secret", DEVICE_SECRET);

  String body = String("{") +
    "\"temp\":"     + String(localTemp, 1) + "," +
    "\"humidity\":" + String(localHum,  1) + "," +
    "\"gas\":"      + String(mq9Value)     + "," +
    "\"alarm\":"    + (gasAlarm ? "true" : "false") + "," +
    "\"location\":\"" + cfg_location + "\"" +
    "}";

  int code = http.POST(body);
  Serial.printf("[API] Push: %d\n", code);

  if (code == 200) {
    String resp = http.getString();
    // Backend can send override:true to disable gas sensor remotely
    if (resp.indexOf("\"override\":true") >= 0) {
      mq9Enabled = false;
      Serial.println("[API] Remote override received — gas sensor disabled");
    }
    // Re-enable if override lifted
    if (resp.indexOf("\"override\":false") >= 0) {
      mq9Enabled = true;
    }
  }
  http.end();
}


// ══════════════════════════════════════════════
//  SENSOR TASKS
// ══════════════════════════════════════════════
void taskDHT() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) localTemp = t;
  if (!isnan(h)) localHum  = h;
}

void taskGas() {
  if (!mq9Enabled) {
    mq9Value = 0;
    gasAlarm  = false;
    inAlert   = false;
    return;
  }
  mq9Value = analogRead(MQ9PIN);
  gasAlarm  = (mq9Value >= MQ9_THRESHOLD);
  inAlert   = gasAlarm;
}


// ══════════════════════════════════════════════
//  WEATHER FETCH (OpenWeatherMap)
// ══════════════════════════════════════════════
void taskWeather() {
  if (cfg_owm_key.length() == 0) return;

  HTTPClient http;
  http.setTimeout(5000);
  http.setInsecure();

  String url = String("http://api.openweathermap.org/data/2.5/weather?q=") +
               cfg_location + "&units=metric&appid=" + cfg_owm_key;
  http.begin(url);

  int code = http.GET();
  if (code == HTTP_CODE_OK) {
    String body = http.getString();
    DynamicJsonDocument doc(2048);
    if (!deserializeJson(doc, body)) {
      apiTemp    = doc["main"]["temp"].as<float>();
      apiHum     = doc["main"]["humidity"].as<int>();
      apiWeather = doc["weather"][0]["main"].as<String>();
      if (doc.containsKey("wind"))
        apiWind  = doc["wind"]["speed"].as<float>();
      apiLoaded  = true;
      Serial.printf("[OWM] %.1f°C  %d%%  %s  %.1fm/s\n",
                    apiTemp, apiHum, apiWeather.c_str(), apiWind);
    }
  } else {
    Serial.printf("[OWM] Error: %d\n", code);
  }
  http.end();
}


// ══════════════════════════════════════════════
//  BUTTON — short press = toggle MQ9
//           long press (5 s) = factory reset
// ══════════════════════════════════════════════
void handleButton() {
  bool reading = digitalRead(BUTTON);

  if (reading != lastButtonState) lastDebounceTime = millis();

  if ((millis() - lastDebounceTime) > debounceDelay) {
    if (reading != buttonState) {
      buttonState = reading;

      if (buttonState == LOW) {
        // Falling edge — start timing
        buttonPressStart = millis();
        longPressHandled = false;
      } else {
        // Rising edge — check if it was a short press
        if (!longPressHandled) {
          mq9Enabled = !mq9Enabled;
          if (!mq9Enabled) {
            gasAlarm = false; inAlert = false; mq9Value = 0;
            digitalWrite(BUZZER, LOW); digitalWrite(LED_PIN, LOW);
            buzzerState = false;
          }
          Serial.printf("[BTN] MQ9 %s\n", mq9Enabled ? "ON" : "OFF");
        }
      }
    }

    // Check for long press while button is held
    if (buttonState == LOW && !longPressHandled) {
      if (millis() - buttonPressStart >= LONG_PRESS) {
        longPressHandled = true;
        factoryReset();
      }
    }
  }
  lastButtonState = reading;
}


// ══════════════════════════════════════════════
//  BUZZER (non-blocking)
// ══════════════════════════════════════════════
void handleBuzzer() {
  if (!inAlert) {
    if (buzzerState) {
      digitalWrite(BUZZER, LOW); digitalWrite(LED_PIN, LOW);
      buzzerState = false;
    }
    return;
  }
  if (millis() - tBuzzer >= BUZZER_INTERVAL) {
    tBuzzer     = millis();
    buzzerState = !buzzerState;
    digitalWrite(BUZZER,  buzzerState ? HIGH : LOW);
    digitalWrite(LED_PIN, buzzerState ? HIGH : LOW);
  }
}


// ══════════════════════════════════════════════
//  DISPLAY TASK
// ══════════════════════════════════════════════
void taskDisplay() {
  unsigned long now = millis();

  if (inAlert) {
    if (now - tAlert >= ALERT_FRAME_STEP) {
      alertFrame = (alertFrame + 1) & 0x07;
      tAlert = now;
    }
    drawAlertAnim();
    tScreen = now;
    return;
  }

  alertFrame = 0;
  if (now - tScreen >= SCREEN_INTERVAL) {
    currentPage = (currentPage + 1) % 3;
    tScreen = now;
  }
  drawCurrentPage();
}

void centerText(const char* text, int y) {
  int x = (128 - u8g2.getStrWidth(text)) / 2;
  if (x < 0) x = 0;
  u8g2.drawStr(x, y, text);
}

void drawPageDots(uint8_t pg) {
  for (uint8_t i = 0; i < 3; i++) {
    uint8_t x = 107 + i * 7;
    if (i == pg) u8g2.drawBox(x,   60, 5, 5);
    else         u8g2.drawFrame(x, 60, 5, 5);
  }
}

void drawCurrentPage() {
  switch (currentPage) {
    case 0: drawHomePage();    break;
    case 1: drawWeatherPage(); break;
    case 2: drawGasPage();     break;
  }
}

// ── Page 0: Indoor sensors ──────────────────
void drawHomePage() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);

  u8g2.drawBox(0, 0, 128, 14);
  u8g2.setDrawColor(0);
  centerText(isPaired ? "CLIMAS [LIVE]" : "CLIMAS", 11);
  u8g2.setDrawColor(1);

  char tStr[12], hStr[12];
  sprintf(tStr, "T: %.1fC", localTemp);
  sprintf(hStr, "H: %.0f%%", localHum);
  u8g2.drawStr(4, 30, tStr);
  u8g2.drawStr(74, 30, hStr);

  u8g2.drawHLine(0, 34, 128);
  if (mq9Enabled) {
    char gStr[12];
    sprintf(gStr, "GAS: %d", mq9Value);
    u8g2.drawStr(4, 50, gStr);
    u8g2.drawStr(74, 50, gasAlarm ? "DANGER" : "SAFE");
  } else {
    centerText("GAS SENSOR OFF", 50);
  }

  drawPageDots(0);
  u8g2.sendBuffer();
}

// ── Page 1: Outdoor weather ──────────────────
void drawWeatherPage() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);

  u8g2.drawBox(0, 0, 128, 14);
  u8g2.setDrawColor(0);
  String header = "WEATHER " + cfg_location;
  header.toUpperCase();
  centerText(header.substring(0, 17).c_str(), 11);
  u8g2.setDrawColor(1);

  if (!apiLoaded) {
    centerText(WiFi.status() == WL_CONNECTED ? "Fetching..." : "OFFLINE", 38);
    drawPageDots(1);
    u8g2.sendBuffer();
    return;
  }

  char wtStr[12], whStr[12];
  sprintf(wtStr, "T: %.1fC", apiTemp);
  sprintf(whStr, "H: %d%%",  apiHum);
  u8g2.drawStr(4, 30, wtStr);
  u8g2.drawStr(74, 30, whStr);

  u8g2.drawHLine(0, 34, 128);
  u8g2.drawStr(4, 50, apiWeather.c_str());
  char wndStr[14];
  sprintf(wndStr, "W:%.1fm/s", apiWind);
  u8g2.drawStr(74, 50, wndStr);

  drawPageDots(1);
  u8g2.sendBuffer();
}

// ── Page 2: Gas detail ──────────────────────
void drawGasPage() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);

  u8g2.drawBox(0, 0, 128, 14);
  u8g2.setDrawColor(0);
  centerText("GAS MONITOR", 11);
  u8g2.setDrawColor(1);

  if (!mq9Enabled) {
    centerText("MQ9 Disabled", 34);
    centerText("Press btn to enable", 50);
    drawPageDots(2);
    u8g2.sendBuffer();
    return;
  }

  char gBuf[12];
  sprintf(gBuf, "LPG: %d", mq9Value);
  u8g2.drawStr(4, 30, gBuf);

  int barLen = map(min(mq9Value, MQ9_THRESHOLD * 2), 0, MQ9_THRESHOLD * 2, 0, 100);
  u8g2.drawFrame(4, 35, 100, 7);
  if (barLen > 0) u8g2.drawBox(4, 35, barLen, 7);

  u8g2.drawHLine(0, 46, 128);
  if (gasAlarm) {
    u8g2.drawBox(30, 49, 68, 13);
    u8g2.setDrawColor(0);
    centerText("!! DANGER !!", 59);
    u8g2.setDrawColor(1);
  } else {
    centerText("[ SAFE ]", 59);
  }

  drawPageDots(2);
  u8g2.sendBuffer();
}

// ── Alert animation ─────────────────────────
void drawAlertAnim() {
  static const uint8_t* const FONTS[8] = {
    u8g2_font_6x12_tf, u8g2_font_6x12_tf,
    u8g2_font_courB18_tf, u8g2_font_fub25_tf,
    u8g2_font_fub25_tf, u8g2_font_fub30_tf,
    u8g2_font_fub25_tf, u8g2_font_courB18_tf,
  };

  u8g2.clearBuffer();
  if (alertFrame >= 3) {
    u8g2.drawFrame(0, 0, 128, 64);
    u8g2.drawFrame(2, 2, 124, 60);
  }

  u8g2.setFont(FONTS[alertFrame]);
  centerText("ALERT!!", 38);

  u8g2.setFont(u8g2_font_6x12_tf);
  char gBuf[20];
  sprintf(gBuf, "GAS: %d", mq9Value);
  centerText(gBuf, 58);

  u8g2.sendBuffer();
}


// ══════════════════════════════════════════════
//  BOOT ANIMATIONS (unchanged from v1)
// ══════════════════════════════════════════════
void showTypingBootScreen() {
  const char* text = "CLIMAS";
  u8g2.setFont(u8g2_font_6x12_tf);
  for (size_t i = 1; i <= strlen(text); i++) {
    char buf[20]; strncpy(buf, text, i); buf[i] = '\0';
    u8g2.clearBuffer();
    centerText(buf, 26);
    int w = map((int)i, 0, (int)strlen(text), 0, 100);
    u8g2.drawFrame(14, 34, 100, 6);
    u8g2.drawBox(14, 34, w, 6);
    u8g2.sendBuffer();
    delay(100);
  }
  delay(600);
}

void showAnimatedBootScreen() {
  u8g2.setFont(u8g2_font_6x12_tf);
  const char* l1 = "CLIMATE + GAS";
  const char* l2 = "INDOOR MONITOR";
  const char* l3 = "v2.0  climas.live";
  int cx1 = (128 - u8g2.getStrWidth(l1)) / 2;
  int cx2 = (128 - u8g2.getStrWidth(l2)) / 2;
  int cx3 = (128 - u8g2.getStrWidth(l3)) / 2;

  for (int x = -(int)u8g2.getStrWidth(l1); x <= cx1; x += 4) {
    u8g2.clearBuffer();
    u8g2.drawStr(x, 20, l1);
    u8g2.sendBuffer(); delay(30);
  }
  for (int x = 128; x >= cx2; x -= 4) {
    u8g2.clearBuffer();
    u8g2.drawStr(cx1, 20, l1);
    u8g2.drawStr(x, 36, l2);
    u8g2.sendBuffer(); delay(30);
  }
  for (int y = 64; y >= 50; y -= 2) {
    u8g2.clearBuffer();
    u8g2.drawStr(cx1, 20, l1);
    u8g2.drawStr(cx2, 36, l2);
    u8g2.drawStr(cx3, y,  l3);
    u8g2.sendBuffer(); delay(20);
  }
  delay(800);
}
