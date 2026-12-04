#include "fake_elm.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <vector>

static int hv(char c) { return c <= '9' ? c - '0' : (toupper((unsigned char)c) - 'A' + 10); }

bool FakeElm::write(const uint8_t* d, size_t n) {
  if (dead) return false;
  for (size_t i = 0; i < n; i++) {
    char c = (char)d[i];
    if (c == '\r') {
      std::string line = in_;
      in_.clear();
      if (echo_) out(line + "\r");
      handle(line);
    } else if (c != '\n') {
      in_ += c;
    }
  }
  return true;
}

int FakeElm::read(uint8_t* d, size_t cap, uint32_t) {
  if (dead) return -1;
  size_t n = 0;
  while (n < cap && !outq_.empty()) { d[n++] = outq_.front(); outq_.pop_front(); }
  return (int)n;
}

std::string FakeElm::hexline(const CanFrame& f) const {
  char b[64];
  int o = 0;
  if (headers_) o += snprintf(b + o, sizeof(b) - o, spaces_ ? "%03X " : "%03X", (unsigned)f.id);
  for (int i = 0; i < f.dlc; i++) o += snprintf(b + o, sizeof(b) - o, spaces_ ? "%02X " : "%02X", f.data[i]);
  std::string s(b);
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

// Print every frame that passes the receive filter; in auto-format mode, answer a First Frame
// with Flow Control so the module sends the rest (what CFC1 does on a real adapter).
void FakeElm::frames_out(uint32_t) {
  bool any = false;
  CanFrame f;
  int guard = 0;
  while (bus_.receive(f, 0) && guard++ < 4096) {
    bool pass;
    if (cra_) pass = f.id == cra_;
    else if (cm_) pass = (f.id & cm_) == (cf_ & cm_);
    else pass = f.id == (uint32_t)(sh_ + 8) || (sh_ == 0x7DF && f.id >= 0x7E8 && f.id <= 0x7EF);
    if (!pass) continue;
    out(hexline(f) + "\r");
    any = true;
    if (caf_ && cfc_ && (f.data[0] >> 4) == 1) {
      CanFrame fc;
      fc.id = f.id - 8;
      fc.dlc = 8;
      memset(fc.data, 0, 8);
      fc.data[0] = 0x30;
      bus_.send(fc, 10);
    }
  }
  if (!any) out("NO DATA\r");
}

bool FakeElm::send_sf_or_multi(const std::vector<uint8_t>& data) {
  CanFrame f;
  f.id = sh_;
  f.dlc = 8;
  memset(f.data, 0, 8);
  if (!caf_) {   // raw: exactly the bytes given (we pad to 8 like the engine does)
    if (data.size() > 8) return false;
    memcpy(f.data, data.data(), data.size());
    return bus_.send(f, 10);
  }
  if (data.size() <= 7) {
    f.data[0] = (uint8_t)data.size();
    memcpy(f.data + 1, data.data(), data.size());
    return bus_.send(f, 10);
  }
  if (kind_ != Stn) return false;   // real ELM327: "?" (data too long)
  // STN: full ISO-TP send, honouring the module's flow control
  f.data[0] = (uint8_t)(0x10 | (data.size() >> 8));
  f.data[1] = (uint8_t)data.size();
  memcpy(f.data + 2, data.data(), 6);
  bus_.send(f, 10);
  size_t pos = 6;
  uint8_t sn = 1;
  while (pos < data.size()) {
    CanFrame fc;
    bool got = false;
    for (int i = 0; i < 64 && !got; i++)
      if (bus_.receive(fc, 0) && fc.id == (uint32_t)(sh_ + 8) && (fc.data[0] >> 4) == 3) got = true;
    if (!got) return false;
    uint8_t bs = fc.data[1], sent = 0;
    while (pos < data.size() && (!bs || sent < bs)) {
      memset(f.data, 0, 8);
      f.data[0] = (uint8_t)(0x20 | (sn++ & 0x0F));
      size_t k = data.size() - pos > 7 ? 7 : data.size() - pos;
      memcpy(f.data + 1, data.data() + pos, k);
      pos += k;
      sent++;
      bus_.send(f, 10);
    }
  }
  return true;
}

void FakeElm::handle(const std::string& raw) {
  commands++;
  std::string line;
  for (char c : raw) if (c != ' ') line += (char)toupper((unsigned char)c);
  if (line.empty()) line = last_;   // bare CR repeats the last command
  last_ = line;
  auto ok = [&]() { out("OK\r\r>"); };
  if (line.rfind("AT", 0) == 0) {
    std::string c = line.substr(2);
    if (c == "Z") { echo_ = true; spaces_ = true; headers_ = false; caf_ = true; cra_ = 0; cm_ = 0; sh_ = 0x7DF;
      out(kind_ == Stn ? "\r\rELM327 v1.4b\r\r>" : "\r\rELM327 v1.5\r\r>"); return; }
    if (c == "I") { out(kind_ == Stn ? "ELM327 v1.4b\r\r>" : "ELM327 v1.5\r\r>"); return; }
    if (c == "E0") { echo_ = false; ok(); return; }
    if (c == "E1") { echo_ = true; ok(); return; }
    if (c == "S0") { spaces_ = false; ok(); return; }
    if (c == "S1") { spaces_ = true; ok(); return; }
    if (c == "H1") { headers_ = true; ok(); return; }
    if (c == "H0") { headers_ = false; ok(); return; }
    if (c == "L0" || c == "L1" || c == "SP6" || c == "AT1" || c == "AT0" || c == "AT2" || c == "CFC1") { ok(); return; }
    if (c == "CAF0") { caf_ = false; ok(); return; }
    if (c == "CAF1") { caf_ = true; ok(); return; }
    if (c == "RV") { out("12.6V\r\r>"); return; }
    if (c == "DPN") { out("6\r\r>"); return; }
    if (c.rfind("ST", 0) == 0 && c.size() == 4) { st_ = (uint8_t)(hv(c[2]) * 16 + hv(c[3])); ok(); return; }
    if (c.rfind("SH", 0) == 0 && c.size() == 5) { sh_ = (uint16_t)(hv(c[2]) * 256 + hv(c[3]) * 16 + hv(c[4])); ok(); return; }
    if (c.rfind("CRA", 0) == 0 && c.size() == 6) {
      if (kind_ == Clone) { out("?\r\r>"); return; }
      cra_ = (uint16_t)(hv(c[3]) * 256 + hv(c[4]) * 16 + hv(c[5])); ok(); return;
    }
    if (c.rfind("CF", 0) == 0 && c.size() == 5) { cf_ = (uint16_t)(hv(c[2]) * 256 + hv(c[3]) * 16 + hv(c[4])); ok(); return; }
    if (c.rfind("CM", 0) == 0 && c.size() == 5) { cm_ = (uint16_t)(hv(c[2]) * 256 + hv(c[3]) * 16 + hv(c[4])); ok(); return; }
    out("?\r\r>");
    return;
  }
  if (line == "STI") { out(kind_ == Stn ? "STN2255 v5.6.19\r\r>" : "?\r\r>"); return; }
  // data: hex bytes
  if (line.size() % 2 || line.empty()) { out("?\r\r>"); return; }
  std::vector<uint8_t> data;
  for (size_t i = 0; i < line.size(); i += 2) {
    if (!isxdigit((unsigned char)line[i]) || !isxdigit((unsigned char)line[i + 1])) { out("?\r\r>"); return; }
    data.push_back((uint8_t)(hv(line[i]) * 16 + hv(line[i + 1])));
  }
  if (!send_sf_or_multi(data)) { out("?\r\r>"); return; }
  frames_out(st_ * 4u);
  out("\r>");
}
