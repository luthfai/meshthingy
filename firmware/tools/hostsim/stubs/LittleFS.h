// Host stub: no flash, so nothing is saved or loaded.
#pragma once
#include <cstddef>
#include <cstdint>
class File {
 public:
  explicit operator bool() const { return false; }
  size_t write(const uint8_t *, size_t n) { return n; }
  size_t read(uint8_t *, size_t) { return 0; }
  void close() {}
};
class LittleFSFS {
 public:
  bool begin(bool = false) { return false; }
  File open(const char *, const char *) { return File(); }
};
extern LittleFSFS LittleFS;
