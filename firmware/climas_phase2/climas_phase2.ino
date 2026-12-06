/*
 * ============================================================
 *  CLIMAS Firmware — Phase 2 (clean UI + cloud + app control)
 *
 *  Flow:
 *   1. First boot: makes hotspot "CLIMAS-XXXXXX". Connect your phone,
 *      the setup page opens, enter your home wifi. Device goes online.
 *   2. Readings run (Home / Weather / Gas pages rotate cleanly).
 *   3. If not paired yet, a separate PAIR screen shows the code. Pair
 *      in the app whenever you like. Once paired the pair screen goes
 *      away and the code never appears on the readings screens.
 *   4. From the app you can change the device's location (weather
 *      updates) and its wifi (device reconnects). The device reads
 *      these each time it checks in.
 *
 *  Parts: DHT11 + MQ9 + SH1106 (or SSD1306) OLED.
 *  Libraries: U8g2, DHT sensor library (+ Adafruit Unified Sensor),
 *  ArduinoJson.  Board: ESP32 Dev Module.
 * ============================================================
 */

#include <Wire.h>
#include <U8g2lib.h>
#include <DHT.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ArduinoJson.h>
#include <esp_random.h>

// ----------  YOUR SUPABASE (already filled in) ----------
const char* SUPABASE_URL = "https://fobuhwuanpumpuolbspk.supabase.co";
const char* SUPABASE_ANON_KEY = "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJpc3MiOiJzdXBhYmFzZSIsInJlZiI6ImZvYnVod3VhbnB1bXB1b2xic3BrIiwicm9sZSI6ImFub24iLCJpYXQiOjE3ODkyOTg5MzcsImV4cCI6MjEwNDg3NDkzN30.uRfbHxJWxWyQjSplWhVKnkxATBNGRvXkEEcr9i5g5bM";

// ----------  OPENWEATHER (for the weather page) ----------
// Free key from openweathermap.org. Replace if this one stops working.
const char* OWM_KEY = "YOUR_OPENWEATHER_KEY";

// ----------  PINS ----------
#define DHT_PIN      4
#define DHT_TYPE     DHT11
#define MQ9_PIN     34
#define BUZZER_PIN  26
#define LED_PIN     27
#define BUTTON_PIN  25
// OLED SDA 21, SCL 22

// ----------  TUNING ----------
#define GAS_THRESHOLD   2000
#define PUSH_INTERVAL   10000UL
#define WEATHER_INTERVAL 60000UL
#define SCREEN_INTERVAL  6000UL
#define DHT_INTERVAL     2000UL
#define GAS_INTERVAL      200UL
#define DISPLAY_INTERVAL  400UL
#define ALERT_FRAME_STEP  260UL
#define DEBOUNCE_MS        50UL
#define LONG_PRESS       5000UL

U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
// If your screen is an SSD1306 (0.96") and looks shifted, use this line instead:
// U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

DHT dht(DHT_PIN, DHT_TYPE);
Preferences prefs;
WebServer   apServer(80);
DNSServer   dnsServer;

// sensors
float localTemp = 26.0, localHum = 65.0;
int   gasLevel = 0;
bool  gasAlarm = false, inAlert = false, mq9Active = true;

// weather
float apiTemp = 0; int apiHum = 0; String apiDesc = "--"; bool apiLoaded = false;

// identity / connection
String DEVICE_ID, DEVICE_SECRET, PAIRING_CODE;
bool   isPaired = false, wifiOK = false, setupMode = false, cloudOK = false;
String cfgSsid, cfgPass, cfgLocation;

// display
uint8_t pageIdx = 0, alertFrame = 0;
bool    buzzerTick = false;

// button
bool btnState = HIGH, lastBtnState = HIGH, btnHeld = false, longHandled = false;
unsigned long lastDebounce = 0, btnPressStart = 0;
unsigned long lastReleaseAt = 0, pendingSingleAt = 0, showPairUntil = 0;
bool pendingSingle = false;

// timers
unsigned long tDHT=0, tGas=0, tDisp=0, tScreen=0, tBuzz=0, tAlert=0, tPush=0, tWifi=0, tWx=0;

// ---------- helpers ----------
void cx(const char* s, int y) { u8g2.drawStr((128 - u8g2.getStrWidth(s)) / 2, y, s); }
void dots(uint8_t active, uint8_t total) {
  int startX = 128 - total*8;
  for (uint8_t i=0;i<total;i++){ int x=startX+i*8; if(i==active) u8g2.drawBox(x,60,5,5); else u8g2.drawFrame(x,60,5,5); }
}
String shortMac() { String m = WiFi.macAddress(); m.replace(":", ""); return m.substring(6); }

// small connection dot, top-right corner: filled = cloud connected, hollow = not
void drawWifi() { if (cloudOK) u8g2.drawDisc(122, 6, 2); else u8g2.drawCircle(122, 6, 2); }
// centered heading, leaving the top-right corner for the dot; left corner stays empty
void drawTitle(const char* name) {
  int w = u8g2.getStrWidth(name);
  int bw = w + 10; if (bw > 100) bw = 100;
  int x = (112 - bw) / 2; if (x < 0) x = 0;
  u8g2.drawBox(x, 0, bw, 14);
  u8g2.setDrawColor(0); u8g2.drawStr(x + 5, 11, name); u8g2.setDrawColor(1);
}
String randomHex(int n) { String s; for (int i=0;i<n;i++) s += String(esp_random() & 0xF, HEX); return s; }

// ---------- apply settings the app changed ----------
void applyConfig(const String& resp) {
  StaticJsonDocument<512> doc;
  if (deserializeJson(doc, resp)) return;
  if ((doc["paired"] | false) && !isPaired) { isPaired = true; prefs.putBool("paired", true); }
  const char* loc = doc["location"] | "";
  if (strlen(loc) && cfgLocation != loc) { cfgLocation = loc; prefs.putString("loc", cfgLocation); apiLoaded = false; tWx = 0; }
  const char* ns = doc["wifi_ssid"] | "";
  const char* np = doc["wifi_pass"] | "";
  if (strlen(ns) && (cfgSsid != ns || cfgPass != String(np))) {
    cfgSsid = ns; cfgPass = np;
    prefs.putString("ssid", cfgSsid); prefs.putString("pass", cfgPass);
    Serial.println("[CFG] New wifi from app, reconnecting to " + cfgSsid);
    WiFi.disconnect(); WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  }
}

// ---------- Supabase ----------
bool supaRPC(const String& fn, const String& body, String& resp) {
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(9000);
  String url = String(SUPABASE_URL) + "/rest/v1/rpc/" + fn;
  if (!http.begin(client, url)) return false;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("apikey", SUPABASE_ANON_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_ANON_KEY);
  int code = http.POST(body);
  resp = http.getString();
  http.end();
  bool ok = code >= 200 && code < 300;
  cloudOK = ok;
  Serial.printf("[RPC %s] %d %s\n", fn.c_str(), code, resp.c_str());
  return ok;
}
void deviceRegister() {
  String body = String("{\"p_mac\":\"") + DEVICE_ID + "\",\"p_secret\":\"" + DEVICE_SECRET +
    "\",\"p_pairing\":\"" + PAIRING_CODE + "\",\"p_location\":\"" + cfgLocation + "\",\"p_fw\":\"2.1.0\"}";
  String r; if (supaRPC("device_register", body, r)) applyConfig(r);
}
void devicePush() {
  String body = String("{\"p_mac\":\"") + DEVICE_ID + "\",\"p_secret\":\"" + DEVICE_SECRET +
    "\",\"p_temp\":" + String(localTemp,1) + ",\"p_humidity\":" + String(localHum,1) +
    ",\"p_gas\":" + String(mq9Active ? gasLevel : -1) + ",\"p_alarm\":" + (gasAlarm?"true":"false") + "}";
  String r; if (supaRPC("device_push", body, r)) applyConfig(r);
}

// ---------- weather ----------
void taskWeather() {
  if (!wifiOK || cfgLocation.length()==0) return;
  WiFiClientSecure client; client.setInsecure();
  HTTPClient http; http.setTimeout(7000);
  String url = String("https://api.openweathermap.org/data/2.5/weather?q=") + cfgLocation + "&units=metric&appid=" + OWM_KEY;
  if (!http.begin(client, url)) return;
  int code = http.GET();
  if (code == 200) {
    StaticJsonDocument<1024> d;
    if (!deserializeJson(d, http.getString())) {
      apiTemp = d["main"]["temp"] | 0.0f;
      apiHum  = d["main"]["humidity"] | 0;
      const char* w = d["weather"][0]["main"] | "--";
      apiDesc = w; apiLoaded = true;
    }
  } else Serial.printf("[OWM] %d\n", code);
  http.end();
}

// ---------- captive portal ----------
const char* SETUP_HTML = R"H(
<!DOCTYPE html><html><head><meta charset="UTF-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>CLIMAS Setup</title><style>
*{box-sizing:border-box;margin:0;padding:0}body{font-family:-apple-system,sans-serif;background:#13161a;color:#eceae3;min-height:100vh;display:flex;align-items:center;justify-content:center;padding:20px}
.card{background:#1b1f25;border:1px solid #2c333b;border-radius:14px;padding:30px;max-width:420px;width:100%}h1{font-size:22px;margin-bottom:6px}.s{color:#9aa1a8;font-size:14px;margin-bottom:22px}
.code{background:#0f1215;border:1px solid #2c333b;border-radius:8px;padding:14px;margin-bottom:22px;text-align:center}.code small{color:#656c73;font-size:11px;letter-spacing:.1em;text-transform:uppercase}.code b{display:block;color:#4fa87b;font-size:26px;letter-spacing:6px;margin-top:4px}
label{display:block;font-size:12px;color:#9aa1a8;margin:14px 0 6px}input{width:100%;padding:12px;background:#13161a;color:#eceae3;border:1px solid #2c333b;border-radius:8px;font-size:15px}
button{width:100%;margin-top:22px;padding:14px;background:#4fa87b;color:#08110c;border:none;border-radius:8px;font-size:16px;font-weight:700}</style></head><body><div class="card">
<h1>CLIMAS setup</h1><p class="s">Connect this device to your wifi. You can pair it and change these later in the app.</p><div class="code"><small>Pairing code</small><b>__CODE__</b></div>
<form method="POST" action="/save"><label>Wifi name</label><input name="ssid" placeholder="Your wifi" required><label>Wifi password</label><input name="pass" type="password" placeholder="Leave blank if open"><label>City (for weather)</label><input name="loc" value="Kumasi"><label>Country code (2 letters)</label><input name="cc" value="GH" maxlength="2">
<button type="submit">Save & connect</button></form></div></body></html>
)H";

void startSetup() {
  setupMode = true;
  WiFi.mode(WIFI_AP); WiFi.softAP(DEVICE_ID.c_str()); delay(200);
  dnsServer.start(53, "*", WiFi.softAPIP());
  apServer.on("/", HTTP_GET, [](){ String p=SETUP_HTML; p.replace("__CODE__",PAIRING_CODE); apServer.send(200,"text/html",p); });
  apServer.on("/save", HTTP_POST, [](){
    cfgSsid=apServer.arg("ssid"); cfgPass=apServer.arg("pass"); { String cty=apServer.arg("loc"); String cc=apServer.arg("cc"); if(cty=="")cty="Kumasi"; if(cc=="")cc="GH"; cc.toUpperCase(); cfgLocation=cty+","+cc; }
    prefs.putString("ssid",cfgSsid); prefs.putString("pass",cfgPass); prefs.putString("loc",cfgLocation);
    apServer.send(200,"text/html","<body style='background:#13161a;color:#eceae3;font-family:sans-serif;text-align:center;padding-top:80px'><h2>Saved. Restarting...</h2></body>");
    delay(1500); ESP.restart();
  });
  apServer.onNotFound([](){ apServer.sendHeader("Location", String("http://")+WiFi.softAPIP().toString()+"/"); apServer.send(302,"text/plain",""); });
  apServer.begin();
}

// ============================================================
//  SCREENS
// ============================================================
void screenHome(uint8_t idx, uint8_t total) {
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf);
  drawTitle("HOUSE SENSORS"); drawWifi();
  char t[12],h[12]; sprintf(t,"T: %.1fC",localTemp); sprintf(h,"H: %.0f%%",localHum);
  u8g2.drawStr(2,30,t); u8g2.drawStr(68,30,h);
  u8g2.drawHLine(0,34,128);
  if (mq9Active){ char g[14]; sprintf(g,"GAS: %d",gasLevel); u8g2.drawStr(2,50,g); u8g2.drawStr(72,50, gasAlarm?"DANGER":"SAFE"); }
  else cx("GAS SENSOR OFF",50);
  dots(idx,total); u8g2.sendBuffer();
}

void screenWeather(uint8_t idx, uint8_t total) {
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf);
  String cty = cfgLocation; int ci=cty.indexOf(','); if(ci>0) cty=cty.substring(0,ci); String hdr=cty+" WEATHER"; hdr.toUpperCase(); if(hdr.length()>18) hdr=hdr.substring(0,18); drawTitle(hdr.c_str()); drawWifi();
  if (!apiLoaded){ cx(wifiOK?"Fetching weather...":"Offline",38); dots(idx,total); u8g2.sendBuffer(); return; }
  char t[12],h[12]; sprintf(t,"T: %.1fC",apiTemp); sprintf(h,"H: %d%%",apiHum);
  u8g2.drawStr(2,30,t); u8g2.drawStr(68,30,h);
  u8g2.drawHLine(0,34,128); u8g2.drawStr(2,50,apiDesc.c_str());
  dots(idx,total); u8g2.sendBuffer();
}

void screenGas(uint8_t idx, uint8_t total) {
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf);
  drawTitle("GAS MONITOR"); drawWifi();
  if (!mq9Active){ cx("MQ9 Disabled",34); cx("Press btn to enable",50); dots(idx,total); u8g2.sendBuffer(); return; }
  char g[14]; sprintf(g,"GAS: %d",gasLevel); u8g2.drawStr(2,30,g);
  int bar=(int)((float)min(gasLevel,GAS_THRESHOLD*2)/(GAS_THRESHOLD*2)*100);
  u8g2.drawFrame(2,35,100,7); if(bar>0) u8g2.drawBox(2,35,bar,7);
  u8g2.drawHLine(0,46,128);
  if (gasAlarm){ u8g2.drawBox(26,49,76,13); u8g2.setDrawColor(0); cx("!! DANGER !!",59); u8g2.setDrawColor(1); }
  else cx("[ SAFE ]",59);
  dots(idx,total); u8g2.sendBuffer();
}

void screenPair(uint8_t idx, uint8_t total) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawBox(0,0,128,14); u8g2.setDrawColor(0); cx("PAIR IN APP",11); u8g2.setDrawColor(1);
  u8g2.setFont(u8g2_font_fub20_tf); cx(PAIRING_CODE.c_str(),46);
  u8g2.setFont(u8g2_font_6x12_tf);
  dots(idx,total); u8g2.sendBuffer();
}
// shown on demand (double tap the button)
void screenCode() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawBox(0,0,128,14); u8g2.setDrawColor(0); cx("PAIR CODE",11); u8g2.setDrawColor(1);
  u8g2.setFont(u8g2_font_fub20_tf); cx(PAIRING_CODE.c_str(),44);
  u8g2.setFont(u8g2_font_5x7_tf); cx(isPaired ? "already paired" : "enter in the app", 60);
  u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.sendBuffer();
}

void screenAlert() {
  static const uint8_t* const F[8] = { u8g2_font_6x12_tf,u8g2_font_6x12_tf,u8g2_font_courB18_tf,u8g2_font_fub25_tf,u8g2_font_fub25_tf,u8g2_font_fub30_tf,u8g2_font_fub25_tf,u8g2_font_courB18_tf };
  u8g2.clearBuffer();
  if (alertFrame>=3){ u8g2.drawFrame(0,0,128,64); u8g2.drawFrame(2,2,124,60); }
  u8g2.setFont(F[alertFrame]); cx("ALERT!!",38);
  u8g2.setFont(u8g2_font_6x12_tf); char g[20]; sprintf(g,"GAS: %d",gasLevel); cx(g,58);
  u8g2.sendBuffer();
}

void screenSetup() {
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf);
  u8g2.drawBox(0,0,128,14); u8g2.setDrawColor(0); cx("SETUP MODE",11); u8g2.setDrawColor(1);
  u8g2.setFont(u8g2_font_5x7_tf); u8g2.drawStr(2,26,"Connect phone to:");
  u8g2.setFont(u8g2_font_6x12_tf); u8g2.drawStr(2,38,DEVICE_ID.c_str());
  u8g2.drawHLine(0,43,128); u8g2.setFont(u8g2_font_5x7_tf); u8g2.drawStr(2,53,"Pair code:");
  u8g2.setFont(u8g2_font_6x12_tf); u8g2.drawStr(2,63,PAIRING_CODE.c_str());
  u8g2.sendBuffer();
}

void bootAnim() {
  u8g2.setFont(u8g2_font_6x12_tf);
  const char* nm = "CLIMAS";
  for (int i=1;i<=(int)strlen(nm);i++){ char b[8]; strncpy(b,nm,i); b[i]='\0'; u8g2.clearBuffer(); cx(b,26);
    int pw=map(i,0,(int)strlen(nm),0,100); u8g2.drawFrame(14,34,100,6); u8g2.drawBox(14,34,pw,6); u8g2.sendBuffer(); delay(110); }
  delay(600);
  u8g2.clearBuffer(); u8g2.drawStr(2,20,"GAS + CLIMATE"); u8g2.drawStr(18,36,"SAFETY MONITOR"); u8g2.drawStr(20,52,"climas.live"); u8g2.sendBuffer();
  delay(1100);
}

// build the rotating page list based on state
uint8_t buildPages(void (*pages[])(uint8_t,uint8_t)) {
  uint8_t n = 0;
  if (!isPaired) pages[n++] = screenPair;      // pair screen only until paired
  pages[n++] = screenHome;
  if (wifiOK)    pages[n++] = screenWeather;
  pages[n++] = screenGas;
  return n;
}

void connectWifi() {
  u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf); cx("Connecting wifi...",30); cx(cfgSsid.c_str(),46); u8g2.sendBuffer();
  WiFi.mode(WIFI_STA); WiFi.begin(cfgSsid.c_str(), cfgPass.c_str());
  unsigned long s=millis(); while (WiFi.status()!=WL_CONNECTED && millis()-s<15000UL) delay(200);
  wifiOK = (WiFi.status()==WL_CONNECTED);
  u8g2.clearBuffer();
  if (wifiOK){ cx("Wifi connected",30); cx(WiFi.localIP().toString().c_str(),46); u8g2.sendBuffer(); delay(900); deviceRegister(); }
  else { cx("Wifi failed",30); cx("check 2.4GHz + pass",46); u8g2.sendBuffer(); delay(1400); }
}

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER_PIN,OUTPUT); pinMode(LED_PIN,OUTPUT); pinMode(BUTTON_PIN,INPUT_PULLUP);
  analogReadResolution(12); digitalWrite(BUZZER_PIN,LOW); digitalWrite(LED_PIN,LOW);
  Wire.begin(21,22); u8g2.begin(); dht.begin();
  bootAnim();

  WiFi.mode(WIFI_STA);
  // the device secret lives in its OWN namespace, so a factory reset (which clears
  // the "climas" config namespace) does not change it. The device keeps its identity
  // and simply reconnects to its cloud record instead of getting stuck unpaired.
  { Preferences idp; idp.begin("climasid", false);
    DEVICE_SECRET = idp.getString("secret","");
    if (DEVICE_SECRET.length()<16){ DEVICE_SECRET = randomHex(16); idp.putString("secret", DEVICE_SECRET); }
    idp.end(); }
  prefs.begin("climas",false);
  DEVICE_ID = "CLIMAS" + shortMac(); DEVICE_ID.toUpperCase();
  PAIRING_CODE = prefs.getString("pcode",""); if(PAIRING_CODE.length()==0){ PAIRING_CODE=String((esp_random()%900000)+100000); prefs.putString("pcode",PAIRING_CODE);}
  isPaired = prefs.getBool("paired",false);
  cfgSsid=prefs.getString("ssid",""); cfgPass=prefs.getString("pass",""); cfgLocation=prefs.getString("loc","Kumasi,GH");

  Serial.println("\nCLIMAS " + DEVICE_ID + " pair=" + PAIRING_CODE + " paired=" + String(isPaired));

  if (cfgSsid.length()==0) startSetup();
  else connectWifi();

  unsigned long n=millis(); tDHT=n; tGas=n; tDisp=n; tScreen=n; tBuzz=n; tPush=n; tWifi=n; tWx=n-WEATHER_INTERVAL+3000;
}

void loop() {
  unsigned long now = millis();

  // button: single tap = gas toggle, double tap = show pair code, long hold = factory reset
  bool rd = digitalRead(BUTTON_PIN);
  if (rd != lastBtnState) lastDebounce = now;
  if (now - lastDebounce > DEBOUNCE_MS) {
    if (rd != btnState) {
      btnState = rd;
      if (btnState == LOW) { btnPressStart = now; btnHeld = true; longHandled = false; }
      else {
        if (btnHeld && !longHandled && (now - btnPressStart < 3000UL)) {
          if (now - lastReleaseAt < 450) {          // second quick tap = double
            pendingSingle = false;                    // cancel the pending single toggle
            showPairUntil = now + 5000UL;             // show the code for 5 s
          } else {                                    // maybe a single, wait to see if a double follows
            pendingSingle = true; pendingSingleAt = now;
          }
          lastReleaseAt = now;
        }
        btnHeld = false;
      }
    }
    if (btnState==LOW && !longHandled && (now - btnPressStart >= LONG_PRESS)) {
      longHandled = true;
      u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x12_tf); cx("Factory reset",34); u8g2.sendBuffer();
      prefs.clear(); delay(1200); ESP.restart();
    }
  }
  lastBtnState = rd;

  // a single tap only fires once we're sure no second tap is coming
  if (pendingSingle && now - pendingSingleAt > 450) {
    pendingSingle = false;
    mq9Active = !mq9Active;
    if (!mq9Active){ gasAlarm=false; inAlert=false; gasLevel=0; digitalWrite(BUZZER_PIN,LOW); digitalWrite(LED_PIN,LOW); buzzerTick=false; }
  }

  if (setupMode) {
    dnsServer.processNextRequest(); apServer.handleClient();
    if (now - tDisp >= 800) { screenSetup(); tDisp = now; }
    return;
  }

  if (WiFi.status()!=WL_CONNECTED) { wifiOK=false; if(now-tWifi>=5000){ WiFi.begin(cfgSsid.c_str(),cfgPass.c_str()); tWifi=now; } }
  else wifiOK = true;

  if (now - tDHT >= DHT_INTERVAL) { float t=dht.readTemperature(),h=dht.readHumidity(); if(!isnan(t))localTemp=t; if(!isnan(h))localHum=h; tDHT=now; }

  if (now - tGas >= GAS_INTERVAL) {
    if (mq9Active){ gasLevel=analogRead(MQ9_PIN); gasAlarm=(gasLevel>=GAS_THRESHOLD); inAlert=gasAlarm; }
    else { gasLevel=0; gasAlarm=false; inAlert=false; }
    tGas = now;
  }

  if (inAlert && mq9Active) {
    digitalWrite(LED_PIN,HIGH);
    if (now - tBuzz >= 400UL) { tBuzz=now; buzzerTick=!buzzerTick; digitalWrite(BUZZER_PIN, buzzerTick?HIGH:LOW); }
  } else { digitalWrite(BUZZER_PIN,LOW); digitalWrite(LED_PIN,LOW); buzzerTick=false; }

  if (wifiOK && now - tWx >= WEATHER_INTERVAL) { taskWeather(); tWx = now; }
  if (now - tPush >= PUSH_INTERVAL) { if (isPaired) devicePush(); else deviceRegister(); tPush = now; }

  if (now - tDisp >= DISPLAY_INTERVAL) {
    tDisp = now;
    if (now < showPairUntil) {
      screenCode();
    } else if (inAlert && mq9Active) {
      if (now - tAlert >= ALERT_FRAME_STEP) { alertFrame=(alertFrame+1)&0x07; tAlert=now; }
      screenAlert(); tScreen=now;
    } else {
      alertFrame = 0;
      void (*pages[5])(uint8_t,uint8_t);
      uint8_t total = buildPages(pages);
      if (now - tScreen >= SCREEN_INTERVAL) { pageIdx=(pageIdx+1)%total; tScreen=now; }
      if (pageIdx >= total) pageIdx = 0;
      pages[pageIdx](pageIdx, total);
    }
  }
}
