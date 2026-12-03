// Host shim: an in-memory key/value store standing in for ESP32 NVS.
#pragma once
#include <map>
#include <string>
struct Preferences {
  static std::map<std::string, int>& m() { static std::map<std::string, int> s; return s; }
  bool begin(const char*, bool = false) { return true; }
  void end() {}
  int getInt(const char* k, int d) { auto it = m().find(k); return it == m().end() ? d : it->second; }
  void putInt(const char* k, int v) { m()[k] = v; }
};
