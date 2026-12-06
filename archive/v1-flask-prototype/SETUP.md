# CLIMAS v2.0 — Complete Setup Guide

Everything you need: firmware → backend → website → first use.

---

## What you need before starting

**Hardware (already assembled)**
- ESP32 DevKit V1 with your CLIMAS circuit

**Accounts (all free)**
- [openweathermap.org](https://openweathermap.org) — API key for weather (free tier = 60 calls/min)
- [render.com](https://render.com) — for hosting the backend (free tier works)
- [africastalking.com](https://africastalking.com) — for emergency voice calls (Ghana)
- GitHub account — for deploying

---

## PART 1 — Firmware

### 1.1 Install Arduino IDE + Board

1. Download Arduino IDE 2.x from arduino.cc
2. Go to **File → Preferences → Additional boards manager URLs** and add:
   ```
   https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
   ```
3. Go to **Tools → Board → Boards Manager** → search `esp32` → install **esp32 by Espressif Systems**

### 1.2 Install Libraries

In **Tools → Manage Libraries**, install:
- `U8g2` by olikraus
- `DHT sensor library` by Adafruit
- `Adafruit Unified Sensor` by Adafruit (dependency)
- `ArduinoJson` by bblanchon

All other libraries (WiFi, HTTPClient, Preferences, WebServer, DNSServer) are built into the ESP32 Arduino core.

### 1.3 Open the firmware

Open `firmware/climas/climas.ino` in Arduino IDE.

### 1.4 Set your backend URL

Near the top of the file, find:
```cpp
#define BACKEND_URL "https://your-climas-backend.onrender.com"
```
Change this to your deployed backend URL (you'll get this in Part 2 before flashing).

If you want to test locally first, use `http://192.168.X.X:5000` (your machine's local IP).

### 1.5 Select board + port

- **Tools → Board → ESP32 Arduino → ESP32 Dev Module**
- **Tools → Port** → select the COM/tty port for your ESP32

### 1.6 Flash

Click **Upload** (→ arrow). Takes about 30 seconds. Done.

---

## PART 2 — Backend

### 2.1 Local test (optional but recommended)

```bash
cd backend
cp .env.example .env
# Edit .env: set JWT_SECRET to any long random string
pip install -r requirements.txt
python app.py
# → Running on http://0.0.0.0:5000
```

Test it: `curl http://localhost:5000/health` → `{"status":"ok",...}`

### 2.2 Deploy to Render (free, public HTTPS URL)

1. Push the `backend/` folder to a GitHub repo
2. Go to [render.com](https://render.com) → **New → Web Service**
3. Connect your GitHub repo
4. Configure:
   - **Build command:** `pip install -r requirements.txt`
   - **Start command:** `python app.py`
   - **Instance type:** Free
5. Add **Environment Variables** (click "Add Environment Variable"):

| Key | Value |
|-----|-------|
| `JWT_SECRET` | any 64-char random string (generate at random.org) |
| `APP_URL` | your Render URL e.g. `https://climas-xyz.onrender.com` |
| `AT_USERNAME` | `sandbox` (for testing) or your AT username |
| `AT_API_KEY` | your Africa's Talking API key |
| `AT_CALLER_ID` | your AT virtual number e.g. `+233XXXXXXXXX` |
| `FLASK_ENV` | `production` |

6. Click **Create Web Service**. Render builds and deploys in ~2 min.
7. Copy the URL (e.g. `https://climas-xyz.onrender.com`)
8. **Put this URL in your firmware** (`BACKEND_URL` constant) and re-flash.

> **Note:** Free Render instances sleep after 15 min of inactivity. The first request wakes them (takes ~30s). Upgrade to $7/mo Starter to keep it always on.

### 2.3 Africa's Talking emergency calls

1. Sign up at [africastalking.com](https://africastalking.com)
2. Go to your dashboard → **Voice** → **Phone Numbers** → purchase a Ghana number (+233)
3. Set your **Voice Callback URL** in AT dashboard to:
   ```
   https://your-backend.onrender.com/api/voice/callback
   ```
4. Put your AT credentials in Render environment variables (step 2.2 above)

> **Sandbox mode:** In sandbox, calls don't go to real phones but you can test the flow. Switch `AT_USERNAME` from `sandbox` to your real username when ready to go live.

---

## PART 3 — Website

### 3.1 Configure the API URL

Open `website/app.js`. At the very top:
```javascript
const API_BASE = localStorage.getItem('climas_api_base') || '';
```

This reads from localStorage, so you can set it without editing code:
```javascript
// Open browser console on your site and run:
localStorage.setItem('climas_api_base', 'https://your-backend.onrender.com');
```

Or hardcode your URL directly in app.js before deploying:
```javascript
const API_BASE = 'https://your-backend.onrender.com';
```

### 3.2 Deploy to GitHub Pages

1. Create a repo on GitHub (e.g. `climas-website`)
2. Push the `website/` folder contents to the repo root (not inside a subfolder)
3. Go to repo **Settings → Pages → Source → Deploy from branch → main**
4. Your site is live at `https://yourusername.github.io/climas-website`

Or use Netlify/Vercel (drag-drop the website folder, faster).

---

## PART 4 — End-to-End First Use

This is the complete flow a new user experiences.

### Step 1: Power on device

Plug in the ESP32. You'll see the CLIMAS boot animation, then:
- **First ever boot:** OLED shows `SETUP MODE` + `CLIMAS-XXXXXX` + a 6-digit code
- **Already set up:** OLED shows `Connecting...` then normal sensor readings

### Step 2: WiFi setup (first boot only)

1. On your phone, go to WiFi settings and connect to **CLIMAS-XXXXXX**
   (the exact name shown on your OLED)
2. A setup page should open automatically (captive portal)
   - If it doesn't open, navigate to `http://192.168.4.1`
3. Fill in:
   - Your home/office WiFi name
   - WiFi password
   - Your city (for weather — e.g. `Accra`, `Kumasi`, `Takoradi`)
   - Your OpenWeatherMap API key (get free at openweathermap.org → API keys)
4. Tap **Save & Connect**
5. The hotspot disappears. Your OLED shows `Connecting...` then `WiFi Connected!`
6. After connecting, OLED shows `CLIMAS` on page 1, `CLIMAS [LIVE]` once paired

### Step 3: Preorder on the website

1. Go to your site (GitHub Pages URL)
2. Browse plans → click **Preorder** → choose **Basic** (₵18) or **Pro** (₵28)
3. Add to cart → Checkout → fill shipping form → **Confirm preorder**
4. Success page shows button: **Activate your device →**

### Step 4: Pair device

1. Click **Activate your device** (routes to `pair.html`)
2. Sign in or create an account (if you haven't already)
3. On the pairing page, enter the **6-digit code** shown on your OLED
   - The code is also shown on the WiFi setup page from Step 2
   - If you missed it: hold the button 5 seconds to factory reset, then redo Step 2
4. Optionally name your device (e.g. "Kitchen")
5. Click **Pair device**
6. Done. Device OLED now shows `CLIMAS [LIVE]`

### Step 5: Dashboard

- Go to `dashboard.html` (or click "Open dashboard" after pairing)
- Live readings appear within 30 seconds (that's the push interval in firmware)
- Pro plan: see charts, weather, alert history
- Basic plan: emergency calls work; dashboard access shows upgrade prompt

---

## Emergency Calls

When gas readings exceed the `MQ9_THRESHOLD` (default: 900 on 12-bit scale):
1. Buzzer and LED start pulsing on the device
2. OLED shows animated `ALERT!!` screen
3. Backend receives the alarm flag
4. Backend checks: user is on Basic or Pro plan AND has an emergency phone set
5. Africa's Talking places a call to that number
6. When answered, an automated voice message warns of gas danger
7. Calls are rate-limited to once every 5 minutes to prevent spam

**Set your emergency phone:**
After signing in, the account settings endpoint accepts PATCH `/api/auth/me`:
```json
{ "emergency_phone": "+233XXXXXXXXX" }
```
You can add this to the website's account/settings page later.

---

## Factory Reset (device)

Hold the button for **5 seconds**. OLED shows `Factory Reset → Restarting...`.
All saved WiFi/location/keys are erased. Device boots into setup mode again.
Use this if you change WiFi network or move the device to a new location.

---

## Troubleshooting

**Device shows "WiFi Failed. Offline mode."**
- Double-check SSID and password in setup portal (case-sensitive)
- If WiFi is 5 GHz only: ESP32 only supports 2.4 GHz — switch to 2.4 GHz band

**Captive portal doesn't open automatically**
- Try navigating to `http://192.168.4.1` manually in your browser
- Make sure you're connected to CLIMAS-XXXXXX, not your home WiFi

**Weather always shows "Fetching..."**
- Check your OWM API key was entered correctly in the setup portal
- New OWM keys take up to 2 hours to activate after registration
- Monitor Serial output (115200 baud) for `[OWM] Error: ...`

**Pairing code "not found"**
- Make sure the device is powered on AND connected to your WiFi (not in setup mode)
- The device must call `/api/devices/register` for the backend to know the code
- Check Serial output for `[API] Register: 200`

**Dashboard shows simulated data, not real device readings**
- Make sure `API_BASE` is set correctly in `app.js`
- Make sure you're logged in (token in localStorage)
- Open browser DevTools → Network tab → check `/api/dashboard` response

**Emergency calls not working**
- Set AT credentials in Render environment variables
- Make sure your AT account has balance and is verified for Ghana
- Check Render logs for `[CALL]` lines
- Test in AT sandbox first before going live

---

## File Summary

```
climas-v2/
├── firmware/
│   └── climas/
│       └── climas.ino          ← Flash this to ESP32
├── backend/
│   ├── app.py                  ← Deploy this to Render
│   ├── requirements.txt
│   └── .env.example            ← Copy to .env and fill in
└── website/
    ├── index.html              ← Home page
    ├── about.html              ← About + contact
    ├── preorder.html           ← Store, checkout, success
    ├── pair.html               ← Device pairing (new)
    ├── dashboard.html          ← Live dashboard
    ├── styles.css              ← Shared styles
    └── app.js                  ← Shared JS (auth, API, cart)
```
