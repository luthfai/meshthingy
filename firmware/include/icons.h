#pragma once

// Pixel-art icons (src/icons.cpp), drawn with uiIcon() / uiMiniIcon().

struct Icon {
  const char *rows[16];  // 16 x 16, '#' = lit
};

struct MiniIcon {
  const char *rows[7];  // 7 x 7
};

extern const Icon ICON_CLOCK, ICON_WEATHER, ICON_GPS, ICON_LEVEL, ICON_TIMER, ICON_STOPWATCH,
    ICON_FLUID, ICON_BATTERY, ICON_SETTINGS, ICON_SYSTEM, ICON_POWER, ICON_MESH,
    ICON_WIFI, ICON_CAT, ICON_CAKE;
extern const MiniIcon MINI_SAT, MINI_ALARM, MINI_STOPWATCH, MINI_MAIL;
