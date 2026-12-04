#include "elm327.h"
#include "fab_platform.h"
#include "isotp.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool is_hex(char c) { return isxdigit((unsigned char)c) != 0; }
static int hexv(char c) { return c <= '9' ? c - '0' : (toupper((unsigned char)c) - 'A' + 10); }

bool ElmTransport::command(const char* cmd, std::string& reply, uint32_t timeoutMs) {
  reply.clear();
  char line[96];
  int n = snprintf(line, sizeof(line), "%s\r", cmd);
  if (trace_) { char t[110]; snprintf(t, sizeof(t), "ELM > %s", cmd); trace_(t); }
  rxbuf_.clear();
  if (!s_.write((const uint8_t*)line, (size_t)n)) return false;
  const uint32_t start = fab_millis();
  uint8_t b[128];
  while (fab_millis() - start < timeoutMs) {
    int got = s_.read(b, sizeof(b), 50);
    if (got < 0) return false;   // link lost
    for (int i = 0; i < got; i++) {
      if (b[i] == '>') {
        reply = rxbuf_;
        rxbuf_.clear();
        // Drop an echo of the command (echo is on until ATE0 lands, and some clones ignore it).
        size_t cl = strlen(cmd);
        while (!reply.empty() && (reply[0] == '\r' || reply[0] == '\n' || reply[0] == ' ')) reply.erase(0, 1);
        if (cl && reply.compare(0, cl, cmd) == 0) reply.erase(0, cl);
        if (trace_) {
          std::string t = "ELM < " + reply;
          for (char& c : t) if (c == '\r' || c == '\n') c = ' ';
          trace_(t.c_str());
        }
        return true;
      }
      if (b[i]) rxbuf_ += (char)b[i];
    }
  }
  return false;
}

bool ElmTransport::at(const char* cmd, uint32_t timeoutMs) {
  std::string r;
  if (!command(cmd, r, timeoutMs)) return false;
  return r.find("OK") != std::string::npos;
}

bool ElmTransport::setTimeout(uint8_t st) {
  if (curSt_ == st) return true;
  char c[12];
  snprintf(c, sizeof(c), "ATST%02X", st);
  if (!at(c)) return false;
  curSt_ = st;
  return true;
}

bool ElmTransport::setAutoFormat(bool on) {
  if (caf_ == on) return true;
  if (!at(on ? "ATCAF1" : "ATCAF0")) return false;
  caf_ = on;
  return true;
}

bool ElmTransport::setHeaders(uint16_t tx, uint16_t rx) {
  char c[16];
  if (tx != curTx_) {
    snprintf(c, sizeof(c), "ATSH%03X", tx & 0x7FF);
    if (!at(c)) return false;
    // (Flow control for long replies: the adapter's automatic mode sends it to reply ID - 8,
    //  which is the request ID on every Ford module.)
    curTx_ = tx;
  }
  if (rx != curRx_) {
    if (craOk_) {
      snprintf(c, sizeof(c), "ATCRA%03X", rx & 0x7FF);
      if (!at(c)) craOk_ = false;   // very old clone: fall back to mask + filter
    }
    if (!craOk_) {
      snprintf(c, sizeof(c), "ATCF%03X", rx & 0x7FF);
      at(c);
      at("ATCM7FF");
    }
    curRx_ = rx;
  }
  return true;
}

bool ElmTransport::init(char* detail, size_t cap) {
  std::string r;
  stn_ = false;
  craOk_ = true;
  caf_ = true;
  curTx_ = curRx_ = 0;
  curSt_ = -1;
  // Wake / clear a half-typed line, then reset.
  command("", r, 600);
  if (!command("ATZ", r, 4000) && !command("ATZ", r, 4000)) {
    snprintf(detail, cap, "No answer from the adapter (is it an ELM327-type OBD adapter?)");
    return false;
  }
  std::string id = r;
  for (char& c : id) if (c == '\r' || c == '\n') c = ' ';
  while (!id.empty() && id[0] == ' ') id.erase(0, 1);
  while (!id.empty() && id.back() == ' ') id.pop_back();
  if (id.find("ELM") == std::string::npos && id.find("STN") == std::string::npos && id.find("OBD") == std::string::npos &&
      id.find("v") == std::string::npos) {
    snprintf(detail, cap, "Unexpected reply \"%.40s\" - not an ELM327-type adapter", id.c_str());
    return false;
  }
  at("ATE0");
  at("ATL0");
  at("ATS0");   // no spaces (some clones ignore this; the parser copes)
  if (!at("ATH1")) { snprintf(detail, cap, "Adapter rejected header mode (ATH1)"); return false; }
  if (!at("ATSP6")) { snprintf(detail, cap, "Adapter can't select CAN 11-bit 500k (ATSP6)"); return false; }
  at("ATCAF1");
  at("ATCFC1");
  at("ATAT1");
  setTimeout(0x40);
  // OBDLink / STN chips: better multi-frame support.
  if (command("STI", r, 1000) && r.find("STN") != std::string::npos) {
    stn_ = true;
    std::string s = r;
    for (char& c : s) if (c == '\r' || c == '\n') c = ' ';
    while (!s.empty() && s[0] == ' ') s.erase(0, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    std::string name;
    if (command("ATI", r, 1000)) { name = r; for (char& c : name) if (c == '\r' || c == '\n') c = ' '; }
    ident_ = "OBDLink-compatible (" + s + ")";
  } else {
    ident_ = id;
  }
  snprintf(detail, cap, "%s, CAN 500k", ident_.c_str());
  return true;
}

float ElmTransport::voltage() {
  std::string r;
  if (!command("ATRV", r, 1000)) return -1;
  float v = -1;
  for (size_t i = 0; i < r.size(); i++)
    if (isdigit((unsigned char)r[i])) { sscanf(r.c_str() + i, "%f", &v); break; }
  return v;
}

// Collect the frames addressed to `rx` from the adapter's reply lines and reassemble the
// ISO-TP message. *pending = the last complete message was a 0x78 "response pending".
int ElmTransport::parse(const std::string& reply, uint16_t rx, uint8_t* resp, size_t cap, bool* pending) {
  *pending = false;
  size_t total = 0, got = 0;
  bool inMulti = false;
  int result = FAB_ERR_TIMEOUT;
  size_t p = 0;
  while (p < reply.size()) {
    size_t e = reply.find_first_of("\r\n", p);
    if (e == std::string::npos) e = reply.size();
    std::string ln = reply.substr(p, e - p);
    p = e + 1;
    std::string h;
    for (char c : ln) if (c != ' ') h += c;
    if (h.empty()) continue;
    if (h.find("NODATA") != std::string::npos) continue;
    if (h.find("CANERROR") != std::string::npos || h.find("BUSERROR") != std::string::npos) return FAB_ERR_BUS;
    if (h.find("BUFFERFULL") != std::string::npos) return FAB_ERR_OVERFLOW;
    bool allHex = h.size() >= 5;
    for (char c : h) if (!is_hex(c)) { allHex = false; break; }
    if (!allHex) continue;   // SEARCHING..., STOPPED, echoes, "?"
    const uint16_t id = (uint16_t)((hexv(h[0]) << 8) | (hexv(h[1]) << 4) | hexv(h[2]));
    if (id != rx) continue;
    uint8_t d[8];
    int n = 0;
    for (size_t i = 3; i + 1 < h.size() && n < 8; i += 2) d[n++] = (uint8_t)((hexv(h[i]) << 4) | hexv(h[i + 1]));
    if (n < 1) continue;
    const uint8_t pci = d[0] >> 4;
    if (pci == 0) {   // single frame
      int len = d[0] & 0x0F;
      if (len < 1 || len > n - 1) continue;
      if ((size_t)len > cap) return FAB_ERR_OVERFLOW;
      memcpy(resp, d + 1, len);
      if (len >= 3 && resp[0] == 0x7F && resp[2] == 0x78) { *pending = true; result = FAB_ERR_TIMEOUT; inMulti = false; continue; }
      *pending = false;
      result = len;
      inMulti = false;
    } else if (pci == 1 && n >= 2) {   // first frame
      total = ((size_t)(d[0] & 0x0F) << 8) | d[1];
      if (total > cap) return FAB_ERR_OVERFLOW;
      got = (size_t)(n - 2) > total ? total : (size_t)(n - 2);
      memcpy(resp, d + 2, got);
      inMulti = true;
      *pending = false;
      result = FAB_ERR_TIMEOUT;
    } else if (pci == 2 && inMulti) {   // consecutive frame
      size_t k = (size_t)(n - 1);
      if (got + k > total) k = total - got;
      memcpy(resp + got, d + 1, k);
      got += k;
      if (got >= total) { result = (int)total; inMulti = false; }
    }
  }
  return result;
}

// Long request on a plain ELM327: First Frame, wait for Flow Control, Consecutive Frames.
int ElmTransport::sendMultiRaw(uint16_t /*tx*/, uint16_t rx, const uint8_t* req, size_t len, std::string& reply) {
  if (!setAutoFormat(false)) return FAB_ERR_LINK;
  char cmd[40];
  auto frame_cmd = [&](const uint8_t* f) {
    int o = 0;
    for (int i = 0; i < 8; i++) o += snprintf(cmd + o, sizeof(cmd) - o, "%02X", f[i]);
  };
  uint8_t f[8];
  memset(f, 0, 8);
  f[0] = (uint8_t)(0x10 | ((len >> 8) & 0x0F));
  f[1] = (uint8_t)len;
  memcpy(f + 2, req, 6);
  frame_cmd(f);
  setTimeout(0xFA);
  std::string r;
  int err = 0;
  size_t pos = 6;
  uint8_t sn = 1;
  for (;;) {
    if (!command(cmd, r, 3000)) { err = FAB_ERR_LINK; break; }
    // find the flow control frame from the module
    uint8_t bs = 0, st = 0;
    bool fc = false;
    size_t p = 0;
    while (p < r.size()) {
      size_t e = r.find_first_of("\r\n", p);
      if (e == std::string::npos) e = r.size();
      std::string h;
      for (size_t i = p; i < e; i++) if (r[i] != ' ') h += r[i];
      p = e + 1;
      if (h.size() >= 9 && is_hex(h[0])) {
        uint16_t id = (uint16_t)((hexv(h[0]) << 8) | (hexv(h[1]) << 4) | hexv(h[2]));
        if (id == rx && hexv(h[3]) == 3) {
          if (hexv(h[4]) != 0) { err = hexv(h[4]) == 2 ? FAB_ERR_OVERFLOW : FAB_ERR_PROTOCOL; break; }
          bs = (uint8_t)((hexv(h[5]) << 4) | hexv(h[6]));
          st = (uint8_t)((hexv(h[7]) << 4) | hexv(h[8]));
          fc = true;
          break;
        }
      }
    }
    if (err) break;
    if (!fc) { err = FAB_ERR_TIMEOUT; break; }
    (void)st;   // command round-trips are far longer than any STmin
    uint32_t sent = 0;
    bool needFc = false;
    while (pos < len) {
      memset(f, 0, 8);
      f[0] = (uint8_t)(0x20 | (sn & 0x0F));
      size_t k = len - pos > 7 ? 7 : len - pos;
      memcpy(f + 1, req + pos, k);
      pos += k;
      sn++;
      sent++;
      frame_cmd(f);
      const bool last = pos >= len;
      const bool blockEnd = bs && sent >= bs && !last;
      if (last || blockEnd) { needFc = blockEnd; break; }
      setTimeout(0x01);   // nothing comes back for a middle frame: don't wait for it
      if (!command(cmd, r, 2000)) { err = FAB_ERR_LINK; break; }
    }
    if (err) break;
    setTimeout(0xFA);     // the last frame gets the module's answer (or the next flow control)
    if (!needFc) {
      if (!command(cmd, reply, 6000)) err = FAB_ERR_LINK;
      break;
    }
    // block boundary: the command for the last frame of the block returns the next FC
  }
  setAutoFormat(true);
  return err;
}

int ElmTransport::request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
                          uint8_t* resp, size_t respCap, uint32_t timeoutMs) {
  if (!reqLen || reqLen > 4095) return FAB_ERR_PROTOCOL;
  if (!setHeaders(txId, rxId)) return FAB_ERR_LINK;
  // Writes, resets, clears and routines can take a while: wait the longest the adapter allows.
  const uint8_t sid = req[0];
  const bool slow = sid == 0x2E || sid == 0x31 || sid == 0x11 || sid == 0x14 || sid == 0x27 || sid == 0x10;
  uint32_t st = slow ? 0xFA : timeoutMs / 4;
  if (st < 0x19) st = 0x19;      // >= 100 ms
  if (st > 0xFA) st = 0xFA;
  std::string reply;
  if (reqLen <= 7 || stn_) {
    if (!setAutoFormat(true) || !setTimeout((uint8_t)st)) return FAB_ERR_LINK;
    char cmd[2 * 4096 + 4];
    int o = 0;
    for (size_t i = 0; i < reqLen && o < (int)sizeof(cmd) - 3; i++) o += snprintf(cmd + o, sizeof(cmd) - o, "%02X", req[i]);
    if (!command(cmd, reply, (uint32_t)st * 4 + 4000)) return FAB_ERR_LINK;
  } else {
    int e = sendMultiRaw(txId, rxId, req, reqLen, reply);
    if (e < 0) return e;
  }
  bool pending = false;
  int r = parse(reply, rxId, resp, respCap, &pending);
  // Still "response pending" when the adapter gave up listening: listen again (a bare CR on an
  // ELM327 repeats the last command, so instead send a harmless TesterPresent and keep reading
  // for the real answer, which the module sends regardless).
  for (int tries = 0; pending && tries < 6; tries++) {
    if (!setTimeout(0xFA)) break;
    if (!command("3E80", reply, 5000)) break;   // TesterPresent, no reply requested
    r = parse(reply, rxId, resp, respCap, &pending);
  }
  return r;
}
