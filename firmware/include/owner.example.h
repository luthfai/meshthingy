// Copy to owner.h (kept out of git) to compile in defaults for where you are.
// The mesh applies them once for each OWNER_VERSION (bump it to push new ones to
// a board that already has settings), and again after Settings > Reset all.
//
// Without owner.h the LoRa radio stays off until you choose your region in
// Settings, which is what you want unless this file describes your own country:
// frequencies and power limits differ, and using another region's is illegal in
// most places.
//
// This example is for Taiwan. For your own community, replace the channel link
// (the "Share channels" link or QR code of the Meshtastic app) and time zone.
#pragma once

#define OWNER_VERSION 1
#define OWNER_TZ_MINUTES 480  // UTC+8, only if the clock is still on UTC
// #define OWNER_BDAY_MONTH 1  // Settings > Birthday
// #define OWNER_BDAY_DAY 31

// The Meshtastic Taiwan community's (臺灣鏈網) channel set, from the QR code
// dated 2026-01-01 on https://blog.reh.tw/archives/4009: region TW, preset
// MediumFast, frequency slot 1 (920.125 MHz), hop limit 3; channels
// MediumFast (public, key AQ==), MeshTW (chat), SignalTest (testing) and
// Emergency! (emergencies only, keep quiet). The keys are the community's own
// published ones.
#define OWNER_CHANNEL_URL                                                                                      \
  "https://meshtastic.org/e/#CgkSAQEoAToCCA8KNxIgisDhHrNpJPlGX3GBJBX6kjuK7KQNp4Z0M7OTDpnX5N4aBk1lc2hUVyUBAAAAKAEwAToCCA8K" \
  "NhIgy1HciVgpl5Hzh05KJUe_umWUH8XhG3UjR1rvZHfUHFUaClNpZ25hbFRlc3QoATABOgIIDwo0EiDLaOd_zp9Ol__gAUB_6YLBvNGjGkJXQ_3R2omj" \
  "T7D9JhoKRW1lcmdlbmN5ISgBOgIIIBIYCAEQBBj6ASALKAU4CEADSAFQG1gByAYB"
