-- ============================================================
--  CLIMAS — Phase 3 backend (alerts, trial, subscription base)
--  Run ONCE in the CLIMAS SQL Editor (top-left says CLIMAS). Safe to re-run.
-- ============================================================

-- devices get a free-trial end date and a plan
alter table public.devices add column if not exists trial_ends_at timestamptz;
alter table public.devices add column if not exists plan text default 'trial';   -- trial | basic | pro | expired

-- a clean log of gas alerts, so the app has an Alerts history
create table if not exists public.alerts (
  id          bigint generated always as identity primary key,
  device_mac  text not null references public.devices(device_mac) on delete cascade,
  gas_value   integer,
  created_at  timestamptz default now()
);
alter table public.alerts enable row level security;
drop policy if exists "alerts read own" on public.alerts;
create policy "alerts read own" on public.alerts for select
  using (exists (select 1 from public.devices d where d.device_mac = alerts.device_mac and d.user_id = auth.uid()));
create index if not exists alerts_mac_time on public.alerts (device_mac, created_at desc);

-- pairing now starts a 30-day free trial
create or replace function public.pair_device(p_code text)
returns json language plpgsql security definer set search_path = public as $$
declare v_dev public.devices;
begin
  select * into v_dev from public.devices where pairing_code = p_code and is_paired = false;
  if not found then
    raise exception 'Code not found. Make sure the device is on and connected to wifi.';
  end if;
  update public.devices
    set user_id = auth.uid(), is_paired = true, pairing_code = null, name = 'My CLIMAS',
        trial_ends_at = now() + interval '30 days', plan = 'trial'
    where id = v_dev.id
    returning * into v_dev;
  return json_build_object('device_mac', v_dev.device_mac, 'name', v_dev.name);
end; $$;
grant execute on function public.pair_device(text) to authenticated;

-- device_push also logs an alert when gas is detected (5-minute cooldown so it doesn't spam)
create or replace function public.device_push(
  p_mac text, p_secret text,
  p_temp double precision, p_humidity double precision,
  p_gas integer, p_alarm boolean
) returns json language plpgsql security definer set search_path = public as $$
declare v_dev public.devices;
begin
  select * into v_dev from public.devices where device_mac = p_mac and device_secret = p_secret;
  if not found then raise exception 'bad device credentials'; end if;

  insert into public.readings (device_mac, temp, humidity, gas_value, gas_alarm)
    values (p_mac, p_temp, p_humidity, p_gas, coalesce(p_alarm,false));

  if coalesce(p_alarm,false) then
    if not exists (select 1 from public.alerts a where a.device_mac = p_mac and a.created_at > now() - interval '5 minutes') then
      insert into public.alerts (device_mac, gas_value) values (p_mac, p_gas);
    end if;
  end if;

  update public.devices set last_seen = now() where device_mac = p_mac;
  return json_build_object(
    'paired', v_dev.is_paired, 'override', coalesce(v_dev.override,false),
    'location', coalesce(v_dev.location,''),
    'wifi_ssid', coalesce(v_dev.wifi_ssid,''), 'wifi_pass', coalesce(v_dev.wifi_pass,''));
end; $$;
grant execute on function public.device_push(text,text,double precision,double precision,integer,boolean) to anon, authenticated;

-- let a user remove/unpair their own device (frees it, clears its trial)
create or replace function public.unpair_device(p_mac text)
returns void language plpgsql security definer set search_path = public as $$
begin
  update public.devices
    set user_id = null, is_paired = false, plan = 'trial', trial_ends_at = null,
        pairing_code = lpad(((floor(random()*900000)+100000))::int::text, 6, '0')
    where device_mac = p_mac and user_id = auth.uid();
end; $$;
grant execute on function public.unpair_device(text) to authenticated;

-- give any already-paired device a trial window if it doesn't have one yet
update public.devices set trial_ends_at = now() + interval '30 days', plan = 'trial'
  where is_paired = true and trial_ends_at is null;
