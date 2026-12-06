# CLIMAS Phase 2 — connect the real device

Your ESP32 with DHT22, MQ2 and the SSD1306 OLED, talking to the cloud and showing up live in the app.

## Wiring

Connect the parts to the ESP32 like this. If your old build already used these pins, you are set.

| Part | ESP32 pin |
|------|-----------|
| OLED SDA | GPIO 21 |
| OLED SCL | GPIO 22 |
| OLED VCC | 3V3 |
| OLED GND | GND |
| DHT22 data | GPIO 4 |
| DHT22 VCC | 3V3 |
| DHT22 GND | GND |
| MQ2 analog (AOUT) | GPIO 34 |
| MQ2 VCC | 5V (VIN) |
| MQ2 GND | GND |
| Buzzer + | GPIO 26 |
| Buzzer − | GND |
| LED + (with resistor) | GPIO 27 |
| LED − | GND |
| Button | GPIO 25 to GND |

Notes. The MQ2 heater wants 5V, so power it from VIN/5V, not 3V3. Its AOUT analog output is fine on GPIO 34. The button uses the chip's internal pull-up, so just wire it between GPIO 25 and GND, no resistor needed.

## Step 1 — database

In Supabase SQL Editor (CLIMAS project, top-left), run phase2-backend.sql once. This adds the secure functions the device uses to announce itself and push readings, and the function the app uses to pair.

## Step 2 — flash the firmware

1. In Arduino IDE, install these libraries from the Library Manager: U8g2, DHT sensor library (and Adafruit Unified Sensor when it asks), ArduinoJson.
2. Open firmware/climas_phase2/climas_phase2.ino.
3. Tools, Board: ESP32 Dev Module. Tools, Port: your board.
4. The firmware is set for your SSD1306 OLED by default. If you ever use a 1.3 inch SH1106 instead and the screen looks garbled, there is a one-line switch near the top of the code to change it.
5. Upload.

Your Supabase details are already baked into the firmware, so there is nothing to fill in.

## Step 3 — set up the device wifi

1. Power on the ESP32. The screen shows SETUP MODE, a hotspot name like CLIMAS-XXXXXX, and a 6-digit pair code.
2. On your phone, open wifi settings and connect to that CLIMAS-XXXXXX hotspot.
3. A setup page should open by itself. If it does not, open a browser and go to 192.168.4.1.
4. Enter your home wifi name and password, and a location. Tap Save and connect.
5. The device restarts, joins your wifi, and the screen shows temperature, humidity, gas, and at the bottom the pair code again.

## Step 4 — pair it in the app (now or later)

After the device is online, the readings pages rotate cleanly. While it is not yet paired, a separate PAIR IN APP screen shows the 6-digit code in the rotation. The code never appears on the readings screens.

1. Open the CLIMAS app, signed into your account.
2. Tap Pair a device (or + Add device at the top).
3. Type the 6-digit code from the device's PAIR screen. Tap Pair device.
4. The pair screen disappears from the device, and the app shows your real readings.

If you skip pairing during setup, that is fine. The device keeps running and showing the code until you pair whenever you want. If you ever miss the code, hold the button 5 seconds to reset and set it up again.

## Manage the device from the app

Once paired, tap Manage device in the app to change:
- Location, which updates the device's weather page.
- Wifi name and password, which makes the device switch networks.

Changes reach the device within a few seconds on its next check-in. One honest limit: changing wifi from the app only works while the device is still online on the old network. If it is already offline, connect to its hotspot and use setup mode instead.

## Test it

Breathe near the MQ2 or hold a gas lighter (unlit, just the gas) close to it for a second. The gas number jumps, and in the app the status moves toward CAUTION or DANGER. Warm the DHT11 with your fingers and the temperature rises. Everything you see on the device now shows on your phone from anywhere.

## If something is off

- Screen garbled: you are likely on an SH1106 screen; switch the one line near the top of the code as noted in Step 2.
- Wifi failed on the device: the ESP32 only joins 2.4 GHz wifi, not 5 GHz. Use your 2.4 GHz network. Double-check the password.
- Pair code says not found in the app: the device must be connected to wifi first, not still in setup mode. Wait until the screen shows readings, then pair.
- Gas reads 0 or stuck: first check the MQ2 is powered from 5V (VIN), not 3V3, and that AOUT goes to GPIO 34. Then note it needs to warm up for a minute or two after power on, and the alarm threshold in the code (MQ9_THRESHOLD) may need tuning. Watch the GAS number on the screen in clean air, then set the threshold above that.
- Nothing pushes: open the Arduino Serial Monitor at 115200 baud. You will see the RPC lines and any error the server returned.

## What Phase 2 proves

A real device, set up from your phone, sending real sensor data to the cloud, showing live in the app, paired to your account. That is the whole product loop working on real hardware. Next phases: subscription and payment, then firmware updates over the air, then push notifications and the emergency call.

## If gas reads 0 (like your first run)

A GAS: 0 on the screen almost always means the MQ2 is not getting power or its output pin is not connected. Check three things: MQ2 VCC goes to 5V / VIN (not 3V3), MQ2 GND to GND, and MQ2 AOUT to GPIO 34. Give it a minute to warm up after power on. In clean air you should see a few hundred or more, not zero. Then tune GAS_THRESHOLD in the code above your clean-air number.
