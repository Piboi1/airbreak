#pragma once
#include <map>
#include <string>
extern std::map<std::string, int> fakeNvs;
struct Preferences {
  void begin(const char *, bool) {}
  int g(const char *k, int d) { return fakeNvs.count(k) ? fakeNvs[k] : d; }
  uint8_t getUChar(const char *k, uint8_t d) { return g(k, d); } bool getBool(const char *k, bool d) { return g(k, d); }
  void putUChar(const char *k, uint8_t v) { fakeNvs[k] = v; } void putBool(const char *k, bool v) { fakeNvs[k] = v; }
};
