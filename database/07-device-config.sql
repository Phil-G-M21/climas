-- ============================================================
--  CLIMAS — Phase 2b (app manages the device)
--  Run ONCE in your CLIMAS project (SQL Editor). Safe to re-run.
--
--  Lets the app change the device's wifi and location. The device
--  reads these back every time it checks in, and applies them:
--  new location updates its weather, new wifi makes it reconnect.
--  (Changing wifi from the app only reaches the device while it is
--   still online on the old network. If it is already offline, use
--   the device's own setup mode instead.)
-- ============================================================

alter table public.devices add column if not exists wifi_ssid text;
alter table public.devices add column if not exists wifi_pass text;

-- device announces itself, and gets its current settings back
create or replace function public.device_register(
  p_mac text, p_secret text, p_pairing text, p_location text, p_fw text
) returns json language plpgsql security definer set search_path = public as $$
declare v_dev public.devices;
begin
  select * into v_dev from public.devices where device_mac = p_mac;
  if not found then
    insert into public.devices (device_mac, device_secret, pairing_code, location, firmware_version, is_paired, last_seen)
    values (p_mac, p_secret, p_pairing, coalesce(p_location,''), coalesce(p_fw,'2.0.0'), false, now())
    returning * into v_dev;
  else
    if v_dev.is_paired and v_dev.device_secret is distinct from p_secret then
      raise exception 'secret mismatch';
    end if;
    update public.devices set
      device_secret    = case when is_paired then device_secret else p_secret end,
      pairing_code     = case when is_paired then pairing_code  else p_pairing end,
      firmware_version = coalesce(p_fw, firmware_version),
      last_seen        = now()
    where device_mac = p_mac
    returning * into v_dev;
  end if;
  return json_build_object(
    'paired', v_dev.is_paired, 'override', coalesce(v_dev.override,false),
    'location', coalesce(v_dev.location,''),
    'wifi_ssid', coalesce(v_dev.wifi_ssid,''), 'wifi_pass', coalesce(v_dev.wifi_pass,''));
end; $$;
grant execute on function public.device_register(text,text,text,text,text) to anon, authenticated;

-- device pushes a reading, and gets its current settings back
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
  update public.devices set last_seen = now() where device_mac = p_mac;
  return json_build_object(
    'paired', v_dev.is_paired, 'override', coalesce(v_dev.override,false),
    'location', coalesce(v_dev.location,''),
    'wifi_ssid', coalesce(v_dev.wifi_ssid,''), 'wifi_pass', coalesce(v_dev.wifi_pass,''));
end; $$;
grant execute on function public.device_push(text,text,double precision,double precision,integer,boolean) to anon, authenticated;
