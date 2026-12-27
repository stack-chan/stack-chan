# Muse conversation for M5StopWatch

This MOD adds Muse push-to-talk and a pairing screen. It keeps the standard
M5StopWatch behavior, but reserves button A for Muse push-to-talk.

Build the M5StopWatch host from this same source revision, then build the MOD:

~~~sh
npm run build:m5stack_stopwatch -- --mode=release
npm run mod:build -- mods/examples/muse_conversation/manifest.json --device m5stack_stopwatch --mode=release
~~~

The host provides the native Muse transport and existing pairing storage. The MOD
contains the interface and does not carry account credentials. The drawer shows
either Start conversation or Pair with Muse. The mini-app launcher always offers
Pair with Muse, including for already paired devices.

## Live calls

Choose Start conversation in the drawer. Hold the yellow A button to speak.
The first press starts a call to the paired Muse. Release A to hear the reply.
Press A again during playback to interrupt and start another turn in the same
call. Choose End conversation in the drawer to hang up. The Muse VM must
accept voice calls. This mode does not require a Gemini key.

## First-time setup

1. Open Settings on the watch at startup. Open the Stack-chan web app's device
   settings in a Web Bluetooth browser and connect to your watch (STK).
2. In the Muse section, enter your Muse SDK token (starts with `mgst_`).
   If the section is missing, check that the web app and Host both support Muse.
3. Save within five minutes of opening Settings. Leave a field blank to keep
   its saved value. The watch never sends these credentials back to the form.
   Reopen Settings if the write window has expired.
4. Set up Wi-Fi on the host, disconnect the settings page and restart the watch.
   In the mini-app menu, open Pair with Muse and follow the prompts on the watch
   and phone. Once paired, start the conversation from the drawer. Hold A to
   speak and release to send.

## Wi-Fi and pairing

Connect the watch through the host Wi-Fi settings before pairing. The phone can
send `provision_v2` with just `action`, `access_token`, `refresh_token`, and
`token_type` (`device`). If Muse asks for Wi-Fi, select the single entry showing the connected SSID
or “Use current connection”. No Wi-Fi password is needed. Like the Linux SDK,
the watch reports `network_ready` and offers only the current connection.
It returns an empty list when disconnected. The BLE handler discards any
`ssid` and `password` fields before handing the account to Muse.

If the host is offline at Save, the watch keeps the previous account. Reconnect
and start pairing again. Once saved, the account remains stored even if the
subsequent Muse authentication fails.
