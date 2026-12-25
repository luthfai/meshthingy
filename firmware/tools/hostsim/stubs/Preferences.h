#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <Arduino.h>

class Preferences {
 public:
  // Byte storage for the "beacon" namespace (beacontest round-trips its
  // state); every other namespace keeps the scripted values below.
  // Function-local so no out-of-class definition is needed in every test
  static std::map<std::string, std::vector<uint8_t>> &store() {
    static std::map<std::string, std::vector<uint8_t>> s;
    return s;
  }

  bool begin(const char *ns, bool) { ns_ = ns; return true; }
  void end() {}
  size_t getBytesLength(const char *key) {
    if (!isBeacon()) return 0;
    auto it = store().find(k(key));
    return it == store().end() ? 0 : it->second.size();
  }
  size_t getBytes(const char *key, void *buf, size_t n) {
    if (!isBeacon()) return 0;
    auto it = store().find(k(key));
    if (it == store().end()) return 0;
    size_t m = std::min(n, it->second.size());
    if (m) memcpy(buf, it->second.data(), m);
    return m;
  }
  size_t putBytes(const char *key, const void *b, size_t n) {
    if (isBeacon()) {
      auto v = static_cast<const uint8_t *>(b);
      store()[k(key)].assign(v, v + n);
    }
    return n;
  }
  bool isBeacon() const { return ns_ && (!strcmp(ns_, "beacon") || !strcmp(ns_, "selftest")); }
  std::string k(const char *key) const { return std::string(ns_) + "/" + key; }
  bool isKey(const char *k) { return k[0] == 'l'; }  // pretend a home is saved
  double getDouble(const char *k, double d) { return k[1] == 'a' ? -6.1950 : 106.8270; }
  size_t putDouble(const char *, double) { return 8; }
  uint32_t getUInt(const char *, uint32_t d) { return d; }
  size_t putUInt(const char *, uint32_t) { return 4; }
  int32_t getInt(const char *, int32_t) { return 23; }
  String getString(const char *, const char *d = "") { return String(d); }
  bool getBool(const char *, bool d = false) { return d; }
  size_t putBool(const char *, bool) { return 1; }
  size_t putString(const char *, const char *s) { return strlen(s); }
  size_t putInt(const char *, int32_t) { return 4; }

 private:
  const char *ns_ = "";
};
