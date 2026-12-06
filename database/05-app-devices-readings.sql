-- ============================================================
--  CLIMAS app — Phase 1 database
--  Run this ONCE in your CLIMAS project (SQL Editor).
--  Confirm the top-left says CLIMAS before running.
--
--  Adds the two tables the app and the device need: devices and
--  readings. Then creates a demo device on your account with some
--  readings, so the app has something live to show before any real
--  hardware exists.
-- ============================================================

-- ---------- DEVICES ----------
create table if not exists public.devices (
  id               uuid primary key default gen_random_uuid(),
  device_mac       text unique not null,          -- e.g. CLIMASA4F2C8
  user_id          uuid references auth.users(id) on delete set null,
  name             text default 'My CLIMAS',
  location         text default '',
  is_paired        boolean default false,
  firmware_version text default '2.0.0',
  override         boolean default false,          -- gas sensor override
  last_seen        timestamptz,
  created_at       timestamptz default now()
);
alter table public.devices enable row level security;

drop policy if exists "devices read own"   on public.devices;
drop policy if exists "devices update own" on public.devices;
create policy "devices read own"   on public.devices for select using (auth.uid() = user_id);
create policy "devices update own" on public.devices for update using (auth.uid() = user_id) with check (auth.uid() = user_id);

-- ---------- READINGS ----------
create table if not exists public.readings (
  id          bigint generated always as identity primary key,
  device_mac  text not null references public.devices(device_mac) on delete cascade,
  temp        double precision,
  humidity    double precision,
  gas_value   integer,
  gas_alarm   boolean default false,
  created_at  timestamptz default now()
);
alter table public.readings enable row level security;

drop policy if exists "readings read own" on public.readings;
create policy "readings read own" on public.readings for select
  using (exists (select 1 from public.devices d where d.device_mac = readings.device_mac and d.user_id = auth.uid()));

create index if not exists readings_mac_time on public.readings (device_mac, created_at desc);

-- ============================================================
--  DEMO DEVICE + READINGS
--  Put the email of the account you use in the app below.
-- ============================================================
insert into public.devices (device_mac, user_id, name, location, is_paired, last_seen)
select 'CLIMASDEMO01', id, 'Demo device', 'Kumasi', true, now()
from auth.users where email = 'YOUR-ACCOUNT-EMAIL'
on conflict (device_mac) do update
  set user_id = excluded.user_id, is_paired = true, last_seen = now();

insert into public.readings (device_mac, temp, humidity, gas_value, gas_alarm) values
  ('CLIMASDEMO01', 28.4, 61, 120, false),
  ('CLIMASDEMO01', 28.6, 60, 160, false),
  ('CLIMASDEMO01', 29.0, 59, 210, false);

-- ------------------------------------------------------------
--  While testing, run THIS line again and again to simulate the
--  device sending a fresh reading. Watch the app update.
--  Change the numbers to push gas up and see caution / danger.
-- ------------------------------------------------------------
-- insert into public.readings (device_mac, temp, humidity, gas_value, gas_alarm)
-- values ('CLIMASDEMO01', 27 + random()*3, 55 + random()*10, (random()*300)::int, false);
