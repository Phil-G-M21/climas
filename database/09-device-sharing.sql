-- ============================================================
--  CLIMAS — device sharing
--  Run ONCE in the CLIMAS SQL Editor (top-left says CLIMAS). Safe to re-run.
--
--  Lets a device owner share a device with another account (by email),
--  so that person sees its readings and alerts on their own phone,
--  read-only. The owner can revoke access any time. Only the owner
--  can manage a device; shared users can only view.
-- ============================================================

create table if not exists public.device_shares (
  id           bigint generated always as identity primary key,
  device_mac   text not null references public.devices(device_mac) on delete cascade,
  owner_id     uuid not null references auth.users(id) on delete cascade,
  shared_with  uuid not null references auth.users(id) on delete cascade,
  created_at   timestamptz default now(),
  unique (device_mac, shared_with)
);
alter table public.device_shares enable row level security;

-- owner sees the shares they created; the shared user sees their own share rows
drop policy if exists "shares owner read"  on public.device_shares;
drop policy if exists "shares shared read" on public.device_shares;
create policy "shares owner read"  on public.device_shares for select using (auth.uid() = owner_id);
create policy "shares shared read" on public.device_shares for select using (auth.uid() = shared_with);

-- helper: does the current user have this device shared to them?
create or replace function public.has_share(p_mac text) returns boolean
language sql security definer stable set search_path = public as $$
  select exists (select 1 from public.device_shares s where s.device_mac = p_mac and s.shared_with = auth.uid());
$$;

-- ---------- let shared users READ the device, its readings and its alerts ----------
drop policy if exists "devices shared read" on public.devices;
create policy "devices shared read" on public.devices for select
  using (public.has_share(device_mac));

drop policy if exists "readings shared read" on public.readings;
create policy "readings shared read" on public.readings for select
  using (public.has_share(device_mac));

drop policy if exists "alerts shared read" on public.alerts;
create policy "alerts shared read" on public.alerts for select
  using (public.has_share(device_mac));

-- ---------- owner shares a device with someone by email ----------
create or replace function public.share_device(p_mac text, p_email text)
returns json language plpgsql security definer set search_path = public as $$
declare v_target uuid; v_owner boolean;
begin
  -- must own the device
  select exists (select 1 from public.devices where device_mac = p_mac and user_id = auth.uid()) into v_owner;
  if not v_owner then raise exception 'You do not own this device.'; end if;
  -- find the target account by email
  select id into v_target from auth.users where lower(email) = lower(trim(p_email));
  if v_target is null then raise exception 'No CLIMAS account found with that email. They need to create an account first.'; end if;
  if v_target = auth.uid() then raise exception 'That is your own account.'; end if;
  insert into public.device_shares (device_mac, owner_id, shared_with)
  values (p_mac, auth.uid(), v_target)
  on conflict (device_mac, shared_with) do nothing;
  return json_build_object('shared_with', p_email);
end; $$;
grant execute on function public.share_device(text,text) to authenticated;

-- ---------- owner revokes a share ----------
create or replace function public.unshare_device(p_mac text, p_shared_with uuid)
returns void language plpgsql security definer set search_path = public as $$
begin
  delete from public.device_shares
  where device_mac = p_mac and shared_with = p_shared_with
    and owner_id = auth.uid();
end; $$;
grant execute on function public.unshare_device(text,uuid) to authenticated;

-- ---------- list who a device is shared with (owner only), with their emails ----------
create or replace function public.device_shares_list(p_mac text)
returns table (shared_with uuid, email text, created_at timestamptz)
language sql security definer set search_path = public as $$
  select s.shared_with, u.email, s.created_at
  from public.device_shares s
  join auth.users u on u.id = s.shared_with
  where s.device_mac = p_mac
    and s.owner_id = auth.uid();
$$;
grant execute on function public.device_shares_list(text) to authenticated;
