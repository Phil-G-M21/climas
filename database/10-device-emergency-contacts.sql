-- ============================================================
--  CLIMAS — second emergency contact per device (owner only)
--  Run ONCE in the CLIMAS SQL Editor (top-left says CLIMAS). Safe to re-run.
--  Adds room for up to 2 owner-set emergency contacts on each device.
--  Owner edits these (existing "devices update own" policy). Shared
--  users only have SELECT and the app hides these fields from them.
-- ============================================================

alter table public.devices add column if not exists emergency_phone   text default '';
alter table public.devices add column if not exists emergency_phone_2 text default '';
