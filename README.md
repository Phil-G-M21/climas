# CLIMAS

Gas and air safety monitor for Ghanaian homes and workplaces. Built in Kumasi.

An ESP32 device watches the air for flammable gas (LPG, butane, propane), sounds a local alarm, and pushes live readings to the cloud. A website sells the device. A mobile app pairs it, shows live readings and history, and manages alerts and sharing.

The local alarm always works, with or without a plan or wifi. The subscription only covers the connected features: dashboard, history, calls, SMS and sharing.

## Gallery

| Current prototype | The app | Managing a device |
|:---:|:---:|:---:|
| <img src="media/prototype-oled-weather.jpg" width="260"> | <img src="media/app-home.jpg" width="260"> | <img src="media/app-manage-device.jpg" width="260"> |
| ESP32 with the OLED showing weather for the location set in the app | Live readings, gas status and outdoor weather | Changing city and wifi from the phone |

| v1 on the breadboard | CLIMAS v3 concept |
|:---:|:---:|
| <img src="media/v1-breadboard.jpg" width="260"> | <img src="media/climas-v3-render.jpg" width="260"> |
| The first build, with a SIM800L for calls | Where the enclosure is heading |

[Watch the prototype running (10 s video)](media/prototype-demo.mp4)

## What's in here

| Folder | What it is |
|--------|-----------|
| root (`*.html`, `climas.js`, `styles.css`) | The website: shop, checkout, accounts, orders, private admin. Served by GitHub Pages. |
| `firmware/climas_phase2/` | Current ESP32 firmware. Wifi setup through a hotspot, pairing code, pushes readings to Supabase, takes location and wifi changes from the app. |
| `database/` | Supabase SQL, numbered in the order they were run. |
| `docs/` | Setup guides for the website and the device. |
| `archive/v1-flask-prototype/` | The first version: Flask backend and the original firmware, before the move to Supabase. |

The mobile app (React Native, Expo) is pushed separately from the build machine into `app/`.

## Stack

- ESP32 (moving to ESP32-S3), Arduino IDE, U8g2
- Supabase: auth, Postgres with row-level security, RPC functions for the device
- Website: plain HTML, CSS and JS on GitHub Pages
- App: React Native with Expo, React Navigation, built with EAS

## Setting up a fresh copy

1. Create a Supabase project and run every file in `database/` in number order in the SQL Editor. Turn off email confirmation.
2. Put your Supabase URL and anon key in `climas.js` and in the firmware.
3. In `database/03-admin-setup.sql`, set your own admin email and a strong password before running it.
4. In the firmware, set your own OpenWeather key (`YOUR_OPENWEATHER_KEY`).
5. Flash the firmware, power the device, connect to its `CLIMAS-XXXXXX` hotspot and enter your wifi, then pair it in the app with the 6-digit code.

Full steps are in `docs/`.

## Where it's going

Next hardware: ESP32-S3, SHT45 (temperature and humidity), BME688 (air quality), MQ-6 (flammable gas), MQ-7 (carbon monoxide), 1.8 inch ST7735 colour screen.

Still to build: emergency calls and SMS (Africa's Talking), push notifications, subscription enforcement, payments (manual MoMo first).

CLIMAS is an early-warning gas indicator, not a certified life-safety alarm.
