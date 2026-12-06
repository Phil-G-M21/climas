-- ============================================================
--  CLIMAS — admin setup (all in one)
--  Run this ONCE in your CLIMAS project (SQL Editor).
--  Confirm the top-left says CLIMAS before running.
--
--  It does three things:
--    1. sets up the admin permission rules
--    2. creates the login  admin@climas.com  /  CHANGE-ME-strong-password
--    3. marks that account as the admin
--
--  Re-running it is safe. To use different credentials, change
--  the two values in the marked block lower down.
-- ============================================================

create extension if not exists pgcrypto with schema extensions;

-- ---------- who is an admin ----------
create table if not exists public.admins (
  user_id  uuid primary key references auth.users(id) on delete cascade,
  added_at timestamptz default now()
);
alter table public.admins enable row level security;

drop policy if exists "admins read own" on public.admins;
create policy "admins read own" on public.admins for select using (auth.uid() = user_id);

-- helper: is the current user an admin?
create or replace function public.is_admin() returns boolean
language sql security definer stable set search_path = public as $$
  select exists (select 1 from public.admins where user_id = auth.uid());
$$;

-- ---------- admin permission rules ----------
drop policy if exists "orders admin read"   on public.orders;
drop policy if exists "orders admin update" on public.orders;
drop policy if exists "orders admin delete" on public.orders;
create policy "orders admin read"   on public.orders for select using (public.is_admin());
create policy "orders admin update" on public.orders for update using (public.is_admin()) with check (public.is_admin());
create policy "orders admin delete" on public.orders for delete using (public.is_admin());

drop policy if exists "order items admin read" on public.order_items;
create policy "order items admin read" on public.order_items for select using (public.is_admin());

drop policy if exists "profiles admin read" on public.profiles;
create policy "profiles admin read" on public.profiles for select using (public.is_admin());

drop policy if exists "contact admin read" on public.contact_messages;
drop policy if exists "contact admin delete" on public.contact_messages;
create policy "contact admin read" on public.contact_messages for select using (public.is_admin());
create policy "contact admin delete" on public.contact_messages for delete using (public.is_admin());

drop policy if exists "products admin read"   on public.products;
drop policy if exists "products admin update" on public.products;
create policy "products admin read"   on public.products for select using (public.is_admin());
create policy "products admin update" on public.products for update using (public.is_admin()) with check (public.is_admin());

-- ============================================================
--  CREATE THE ADMIN LOGIN
--  Change these two values if you want different credentials.
-- ============================================================
do $$
declare
  new_id uuid := gen_random_uuid();
  admin_email text := 'admin@climas.com';   -- <- your admin email
  admin_pass  text := 'CHANGE-ME-strong-password';           -- <- your admin password
begin
  if not exists (select 1 from auth.users where email = admin_email) then
    insert into auth.users (
      instance_id, id, aud, role, email, encrypted_password,
      email_confirmed_at, created_at, updated_at,
      raw_app_meta_data, raw_user_meta_data,
      confirmation_token, recovery_token, email_change_token_new, email_change
    ) values (
      '00000000-0000-0000-0000-000000000000',
      new_id, 'authenticated', 'authenticated', admin_email,
      extensions.crypt(admin_pass, extensions.gen_salt('bf')),
      now(), now(), now(),
      '{"provider":"email","providers":["email"]}'::jsonb,
      '{}'::jsonb,
      '', '', '', ''
    );

    insert into auth.identities (
      id, provider_id, user_id, identity_data, provider,
      last_sign_in_at, created_at, updated_at
    ) values (
      gen_random_uuid(),
      new_id::text,
      new_id,
      json_build_object('sub', new_id::text, 'email', admin_email)::jsonb,
      'email',
      now(), now(), now()
    );
  end if;
end $$;

-- ---------- mark that account as admin ----------
insert into public.admins (user_id)
select id from auth.users where email = 'admin@climas.com'
on conflict do nothing;

-- ---------- confirm it worked ----------
select u.email, (a.user_id is not null) as is_admin
from auth.users u
left join public.admins a on a.user_id = u.id
where u.email = 'admin@climas.com';
