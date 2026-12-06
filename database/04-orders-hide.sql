-- ============================================================
--  CLIMAS — order removal (per side)
--  Run this ONCE in your CLIMAS project (SQL Editor).
--  Confirm the top-left says CLIMAS before running.
--
--  Makes "remove order" independent for each side:
--   - you removing an order only hides it from your admin list
--   - the customer keeps their copy and can remove it themselves
--  Nothing is ever hard-deleted, so one side can never wipe the
--  other's record.
-- ============================================================

alter table public.orders add column if not exists admin_hidden    boolean default false;
alter table public.orders add column if not exists customer_hidden boolean default false;

-- a customer can remove ONLY their own order from their own view,
-- and can change nothing else. Runs safely as a definer function.
create or replace function public.hide_my_order(order_id uuid)
returns void language plpgsql security definer set search_path = public as $$
begin
  update public.orders
     set customer_hidden = true
   where id = order_id
     and user_id = auth.uid();
end;
$$;

grant execute on function public.hide_my_order(uuid) to authenticated;
