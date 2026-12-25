#pragma once
#include <cmath>

struct TinyGPSPlus {
  static double distanceBetween(double lat1, double long1, double lat2, double long2) {
    double delta = (long1 - long2) * M_PI / 180, sdlong = sin(delta), cdlong = cos(delta);
    lat1 *= M_PI / 180;
    lat2 *= M_PI / 180;
    double slat1 = sin(lat1), clat1 = cos(lat1), slat2 = sin(lat2), clat2 = cos(lat2);
    delta = (clat1 * slat2) - (slat1 * clat2 * cdlong);
    delta = delta * delta + (clat2 * sdlong) * (clat2 * sdlong);
    delta = sqrt(delta);
    double denom = (slat1 * slat2) + (clat1 * clat2 * cdlong);
    return atan2(delta, denom) * 6372795;
  }
  static double courseTo(double lat1, double long1, double lat2, double long2) {
    double dlon = (long2 - long1) * M_PI / 180;
    lat1 *= M_PI / 180;
    lat2 *= M_PI / 180;
    double a1 = sin(dlon) * cos(lat2);
    double a2 = sin(lat1) * cos(lat2) * cos(dlon);
    a2 = cos(lat1) * sin(lat2) - a2;
    a2 = atan2(a1, a2);
    if (a2 < 0.0) a2 += 2 * M_PI;
    return a2 * 180 / M_PI;
  }
  static const char *cardinal(double course) {
    static const char *dirs[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                 "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    return dirs[(int)((course + 11.25f) / 22.5f) % 16];
  }
};
