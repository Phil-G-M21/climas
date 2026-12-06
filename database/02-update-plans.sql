-- ============================================================
--  CLIMAS — plan update
--  Run this ONCE in your CLIMAS project, since you already ran
--  the first schema. It swaps the old single plan for the two
--  tiers (Basic and Pro).
--  SQL Editor -> New query -> paste -> Run. Confirm top-left
--  says CLIMAS, not sway-store.
-- ============================================================

-- remove the old plan rows
delete from public.products where slug in ('connect-monthly', 'connect-yearly');

-- add the two tiers (skips if they somehow already exist)
insert into public.products (slug, name, description, kind, price_pesewas, period, sort) values
  ('connect-basic', 'CLIMAS Connect Basic',
   'SMS alerts and the live dashboard. No automatic call. Chosen in the app after the free month.',
   'plan', 1800, 'month', 2),
  ('connect-pro', 'CLIMAS Connect Pro',
   'Everything in Basic plus the automatic phone call, multiple emergency contacts and multiple devices.',
   'plan', 2500, 'month', 3)
on conflict (slug) do nothing;

-- keep the device row correct too (no change if already set)
update public.products set price_pesewas = 40000 where slug = 'climas-device';

-- check the result
select slug, name, price_pesewas, period from public.products order by sort;
