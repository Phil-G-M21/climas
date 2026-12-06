-- ============================================================
--  CLIMAS — reset devices (fix "code not found" pairing)
--  Run in the CLIMAS SQL Editor (top-left says CLIMAS).
--
--  Clears the demo device and any stale device rows so your real
--  board can announce itself again with a clean, matching code.
--  Readings for those devices clear with them (cascade). Your
--  account, orders and messages are not touched.
-- ============================================================

delete from public.devices;

-- (readings are removed automatically by the cascade)

-- after this: factory-reset the board (hold the button 5 seconds),
-- set up its wifi again through the hotspot, let it show a code,
-- then pair that code in the app.
