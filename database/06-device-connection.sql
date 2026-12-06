-- ============================================================
--  CLIMAS — Phase 2 backend (device connection)
--  Run this ONCE in your CLIMAS project (SQL Editor).
--  Confirm top-left says CLIMAS. Safe to re-run.
--
--  Adds the secure way for a real device to announce itself and
--  push readings, and for the app to pair a device by code.
--  The device never touches your tables directly. It calls these
--  functions, which check the device's own secret first.
-- ============================================================

-- device needs a secret and a pairing code
alter table public.devices add column if not exists device_secret text;
alter table public.devices add column if not exists pairing_code  text;

-- ---------- device announces itself ----------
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
    -- a paired device must keep proving the same secret; an unpaired one may re-provision
    if v_dev.is_paired and v_dev.device_secret is distinct from p_secret then
      raise exception 'secret mismatch';
    end if;
    update public.devices set
      device_secret    = case when is_paired then device_secret else p_secret end,
      pairing_code     = case when is_paired then pairing_code  else p_pairing end,
      location         = coalesce(p_location, location),
      firmware_version = coalesce(p_fw, firmware_version),
      last_seen        = now()
    where device_mac = p_mac
    returning * into v_dev;
  end if;
  return json_build_object('paired', v_dev.is_paired, 'override', coalesce(v_dev.override,false));
end; $$;
grant execute on function public.device_register(text,text,text,text,text) to anon, authenticated;

-- ---------- device pushes a reading ----------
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
  return json_build_object('paired', v_dev.is_paired, 'override', coalesce(v_dev.override,false));
end; $$;
grant execute on function public.device_push(text,text,double precision,double precision,integer,boolean) to anon, authenticated;

-- ---------- app pairs a device by its 6-digit code ----------
create or replace function public.pair_device(p_code text)
returns json language plpgsql security definer set search_path = public as $$
declare v_dev public.devices;
begin
  select * into v_dev from public.devices where pairing_code = p_code and is_paired = false;
  if not found then
    raise exception 'Code not found. Make sure the device is on and connected to wifi.';
  end if;
  update public.devices
    set user_id = auth.uid(), is_paired = true, pairing_code = null, name = 'My CLIMAS'
    where id = v_dev.id
    returning * into v_dev;
  return json_build_object('device_mac', v_dev.device_mac, 'name', v_dev.name);
end; $$;
grant execute on function public.pair_device(text) to authenticated;

-- keep the demo device out of the way once you have a real one (optional):
-- delete from public.devices where device_mac = 'CLIMASDEMO01';
