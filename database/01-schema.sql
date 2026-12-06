-- ============================================================
--  CLIMAS — Supabase schema
--  Run this once in your CLIMAS project:
--  Supabase dashboard -> SQL Editor -> New query -> paste -> Run
-- ============================================================

-- ---------- PROFILES ----------
-- One row per user, created automatically on sign up.
create table if not exists public.profiles (
  id              uuid primary key references auth.users(id) on delete cascade,
  full_name       text default '',
  phone           text default '',
  emergency_phone text default '',
  city            text default '',
  created_at      timestamptz default now()
);

alter table public.profiles enable row level security;

create policy "profiles read own"   on public.profiles for select using (auth.uid() = id);
create policy "profiles update own" on public.profiles for update using (auth.uid() = id);
create policy "profiles insert own" on public.profiles for insert with check (auth.uid() = id);

-- auto-create a profile whenever a new auth user signs up
create or replace function public.handle_new_user()
returns trigger language plpgsql security definer set search_path = public as $$
begin
  insert into public.profiles (id, full_name)
  values (new.id, coalesce(new.raw_user_meta_data->>'full_name', ''));
  return new;
end;
$$;

drop trigger if exists on_auth_user_created on auth.users;
create trigger on_auth_user_created
  after insert on auth.users
  for each row execute function public.handle_new_user();


-- ---------- PRODUCTS ----------
-- The device and the subscription plan. Prices in pesewas (400 cedis = 40000).
-- These prices are PLACEHOLDERS. Change them here anytime, no code change needed.
create table if not exists public.products (
  id           uuid primary key default gen_random_uuid(),
  slug         text unique not null,
  name         text not null,
  description  text default '',
  kind         text not null default 'device',   -- 'device' | 'plan'
  price_pesewas integer not null default 0,
  period       text default '',                  -- '', 'month', 'year'
  active       boolean default true,
  sort         integer default 0
);

alter table public.products enable row level security;
create policy "products public read" on public.products for select using (active = true);

insert into public.products (slug, name, description, kind, price_pesewas, period, sort) values
  ('climas-device', 'CLIMAS device',
   'Gas and air safety monitor with LPG and carbon monoxide sensing, loud alarm, screen and backup battery.',
   'device', 40000, '', 1),
  ('connect-basic', 'CLIMAS Connect Basic',
   'SMS alerts and the live dashboard. No automatic call. Chosen in the app after the free month.',
   'plan', 1800, 'month', 2),
  ('connect-pro', 'CLIMAS Connect Pro',
   'Everything in Basic plus the automatic phone call, multiple emergency contacts and multiple devices.',
   'plan', 2500, 'month', 3)
on conflict (slug) do nothing;


-- ---------- ORDERS ----------
create table if not exists public.orders (
  id              uuid primary key default gen_random_uuid(),
  user_id         uuid not null references auth.users(id) on delete cascade,
  status          text not null default 'pending_payment',
    -- pending_payment | paid | shipped | delivered | cancelled
  subtotal_pesewas integer not null default 0,
  shipping_name   text default '',
  shipping_phone  text default '',
  shipping_city   text default '',
  shipping_address text default '',
  momo_reference  text default '',
  note            text default '',
  created_at      timestamptz default now()
);

alter table public.orders enable row level security;
create policy "orders read own"   on public.orders for select using (auth.uid() = user_id);
create policy "orders insert own" on public.orders for insert with check (auth.uid() = user_id);
-- updates (marking paid/shipped) are done by you as admin via the dashboard,
-- so no public update policy is granted here.


-- ---------- ORDER ITEMS ----------
create table if not exists public.order_items (
  id             uuid primary key default gen_random_uuid(),
  order_id       uuid not null references public.orders(id) on delete cascade,
  product_slug   text not null,
  name_snapshot  text not null,
  price_pesewas  integer not null default 0,
  qty            integer not null default 1
);

alter table public.order_items enable row level security;
create policy "order items read own" on public.order_items for select
  using (exists (select 1 from public.orders o where o.id = order_id and o.user_id = auth.uid()));
create policy "order items insert own" on public.order_items for insert
  with check (exists (select 1 from public.orders o where o.id = order_id and o.user_id = auth.uid()));


-- ---------- CONTACT MESSAGES ----------
create table if not exists public.contact_messages (
  id         uuid primary key default gen_random_uuid(),
  name       text not null,
  email      text not null,
  subject    text default '',
  message    text not null,
  created_at timestamptz default now()
);

alter table public.contact_messages enable row level security;
-- anyone (including signed-out visitors) can send a message,
-- but nobody can read them from the browser. You read them in the dashboard.
create policy "contact insert anyone" on public.contact_messages for insert with check (true);

-- ============================================================
--  After running this:
--  1. Authentication -> Providers -> Email: turn OFF "Confirm email"
--     (matches your SWAY setup, avoids free-tier email limits).
--  2. Put your project URL + anon key into climas.js.
-- ============================================================
