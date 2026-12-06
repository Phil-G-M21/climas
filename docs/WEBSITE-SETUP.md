# CLIMAS website — setup

The site is a set of plain HTML/CSS/JS files, same stack as SWAY: GitHub Pages for the pages, Supabase for accounts, orders, and messages. No build step, no framework.

## Files

- index.html — home
- shop.html — the device, plan chooser, add to checkout
- checkout.html — shipping details, creates the order
- account.html — sign in, create account, your orders, profile
- about.html — the story
- contact.html — message form and contact details
- styles.css — the shared dark theme, used by every page
- climas.js — shared logic: Supabase, auth, cart, orders
- schema.sql — the database, run once in Supabase

## 1. Create the Supabase project

1. Go to supabase.com, create a new project (a separate one from SWAY, call it climas).
2. Open SQL Editor, click New query, paste all of schema.sql, and Run. That builds every table, the security rules, and the three product rows.
3. Go to Authentication, then Providers, then Email, and turn OFF "Confirm email". This matches SWAY and avoids the free-tier email limits, so accounts work straight away.

## 2. Connect the site to Supabase

1. In Supabase go to Project Settings, then API.
2. Copy the Project URL and the anon public key.
3. Open climas.js and paste them at the top:

   ```
   const SUPABASE_URL      = 'https://your-project-ref.supabase.co';
   const SUPABASE_ANON_KEY = 'your-anon-public-key';
   ```

The anon key is meant to live in the browser. The security rules in schema.sql are what actually protect the data, so this is safe.

## 3. Put in your real contact details

In contact.html, near the bottom, set your WhatsApp number:

```
const WHATSAPP = '233200000000';
```

and update the email and Instagram links in that page to your real ones.

## 4. Deploy to GitHub Pages

1. Create a repo, put all these files in the root (not in a subfolder).
2. Repo Settings, then Pages, then Source: Deploy from branch, main.
3. Your site goes live at the Pages URL. Point climas.live at it when you are ready.

## What works right now

- Create account and sign in
- Browse the shop and buy the device (no plan chosen here, that happens in the app after the free month)
- Place an order (saved to Supabase with status pending_payment)
- See your orders and status in your account
- Edit your profile, including the emergency contact number
- Send a contact message (saved to Supabase)

## What is deliberately left for later

- Online payment. Checkout creates the order as pending_payment. You confirm and arrange payment the manual MoMo way for now, exactly like SWAY. When you register the business and pick Hubtel or Paystack, the payment step drops into checkout.html without touching anything else.
- Moving orders along (pending to paid to shipped to delivered). For now you do this in the Supabase Table editor by editing the order's status. An admin page can come later if you want one.

## Plans and prices

Prices live in the products table in Supabase, not in the code. To change a price, edit the price_pesewas value on that row (values are in pesewas, so 400 cedis is 40000). The site reads from there, so nothing in the code needs touching.

Two subscription tiers are shown on the site as information only. Buyers see them so there is no surprise, but the actual choice happens in the app after the free month:

- Basic, 18 a month: SMS alerts and the live dashboard.
- Pro, 25 a month: everything in Basic plus the automatic phone call, multiple emergency contacts and multiple devices.

A yearly plan at a discount is also chosen in the app.

If you already ran the first schema.sql (which had a single plan), run update-plans.sql once in the SQL Editor to swap it for these two tiers.

## Emergency contact and the device

The number the device calls or texts is not set on the website. The user sets and changes it in the CLIMAS app, and every change syncs down to the device through the backend. Pairing, live readings, choosing a plan, and the emergency contact all live in the app.

## Admin page

admin.html is your control panel: order management, complaints (contact messages), product and pricing control, and an overview with order counts and confirmed revenue. It is not linked from the public site. You reach it by going to yourdomain/admin.html directly.

It is protected by the database, not by hiding the page. Only accounts on the admins list can see any data, so it is safe that the page exists.

To set it up:
1. In Supabase go to Authentication, then Users, then Add user. Enter email admin@climas.com and password CHANGE-ME-strong-password, turn ON Auto Confirm User, and create it.
2. Run admin-setup.sql once in the SQL Editor (confirm top-left says CLIMAS). It sets up the admin permissions and marks admin@climas.com as admin. The last line prints the admin row so you can see it worked.
3. Go to admin.html, sign in with admin@climas.com and CHANGE-ME-strong-password, and you are in.

To add another admin later, run just that last insert with their email.

In the admin page you can move an order through pending payment, paid, shipped, delivered, or cancelled, read every complaint, and change the device or plan prices (in cedis) or turn a product off so it leaves the shop.
