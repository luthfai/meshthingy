#pragma once

// WiFi while the WiFi app is open (it keeps the screen awake), or all the time
// with Settings > WiFi: Always (a stationary node; then only the home network,
// retried until it answers, and the chip doesn't light-sleep). It joins the
// home network saved on the web page, or else (only with the app open) opens
// its own hotspot ("meshthingy-xxxx", password on screen). Either way it serves a web page at
// the address the app shows: status, mesh messages (read and send), nodes,
// settings, and firmware upload. On the home network it also sets the clock.
// The page has no login: anyone on the same network can use it.

enum class NetMode { Off, Joining, Home, Hotspot };

void netStart(bool hotspot);  // hotspot = false: the home network if one is saved
void netStop();
void netService();            // web requests and connection state; powerService() calls it
// The WiFi app is open: a failed join falls back to the hotspot. Closing it
// switches WiFi off, or back to the home network with Settings > WiFi: Always.
void netAppOpen(bool open);
void netApplySettings();      // at boot and after Settings > WiFi changes
NetMode netMode();
const char *netSsid();        // the network joined, or our hotspot's name
const char *netHotspotPassword();
const char *netAddress();     // "192.168.4.1", or the address on the home network
bool netHasHome();            // a home network is saved
int netUpdateProgress();      // firmware upload %, -1 when none is running
