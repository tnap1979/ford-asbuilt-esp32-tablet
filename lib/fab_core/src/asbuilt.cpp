#include "asbuilt.h"
#include "fab_platform.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool AbBlock::dirty() const { return memcmp(data, orig, len) != 0; }
int AbModule::dirtyCount() const {
  int n = 0;
  for (int i = 0; i < count; i++) n += blocks[i].dirty() ? 1 : 0;
  return n;
}
AbBlock* AbModule::find(uint8_t block) {
  for (int i = 0; i < count; i++)
    if (blocks[i].block == block) return &blocks[i];
  return nullptr;
}
void AbModule::revert() {
  for (int i = 0; i < count; i++) memcpy(blocks[i].data, blocks[i].orig, blocks[i].len);
}

int ab_line_count(const AbBlock& b) { return (b.len + AB_LINE_BYTES - 1) / AB_LINE_BYTES; }
int ab_line_len(const AbBlock& b, int line) {
  int off = (line - 1) * AB_LINE_BYTES;
  if (line < 1 || off >= b.len) return 0;
  int n = b.len - off;
  return n > AB_LINE_BYTES ? AB_LINE_BYTES : n;
}

static uint8_t bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

uint8_t ab_checksum(uint16_t addr, uint8_t block, uint8_t line, const uint8_t* data, int n) {
  uint32_t s = (addr >> 8) + (addr & 0xFF) + bcd(block) + bcd(line);
  for (int i = 0; i < n; i++) s += data[i];
  return (uint8_t)s;
}

void ab_format_addr(uint16_t addr, uint8_t block, uint8_t line, char* out, size_t cap) {
  snprintf(out, cap, "%03X-%02d-%02d", addr, block, line);
}

void ab_format_line(uint16_t addr, const AbBlock& b, int line, char* out, size_t cap) {
  int n = ab_line_len(b, line);
  const uint8_t* d = b.data + (line - 1) * AB_LINE_BYTES;
  char hex[2 * (AB_LINE_BYTES + 1) + 1];
  int h = 0;
  for (int i = 0; i < n; i++) h += snprintf(hex + h, sizeof(hex) - h, "%02X", d[i]);
  snprintf(hex + h, sizeof(hex) - h, "%02X", ab_checksum(addr, b.block, (uint8_t)line, d, n));
  int o = snprintf(out, cap, "%03X-%02d-%02d", addr, b.block, line);
  for (int i = 0; hex[i] && o + 2 < (int)cap; i++) {
    if (i % 4 == 0) out[o++] = ' ';
    out[o++] = hex[i];
  }
  out[o] = 0;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = (char)toupper((unsigned char)c);
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// FORScan writes block/line bytes with the high nibble as a letter: G=0, H=1, I=2 ...
static int gbyte(char hi, char lo) {
  hi = (char)toupper((unsigned char)hi);
  if (hi < 'G' || hi > 'V' || hexval(lo) < 0) return -1;
  return ((hi - 'G') << 4) | hexval(lo);
}

bool ab_parse_line(const char* text, uint16_t& addr, uint8_t& block, uint8_t& line,
                   uint8_t* data, int& n, bool& checksumOk) {
  char s[64];
  int h = 0;
  for (const char* p = text; *p && *p != '\n' && *p != ';' && *p != '#'; p++) {
    if (isalnum((unsigned char)*p)) {
      if (h >= (int)sizeof(s) - 1) return false;
      s[h++] = *p;
    } else if (*p != ' ' && *p != '-' && *p != '\t' && *p != '\r' && *p != ':') {
      return false;
    }
  }
  s[h] = 0;
  if (h < 7 + 4 || ((h - 7) % 2) != 0) return false;
  for (int i = 0; i < 3; i++)
    if (hexval(s[i]) < 0) return false;
  addr = (uint16_t)((hexval(s[0]) << 8) | (hexval(s[1]) << 4) | hexval(s[2]));
  int blk, ln;
  if (gbyte(s[3], s[4]) >= 0) {  // FORScan form
    blk = gbyte(s[3], s[4]);
    ln = gbyte(s[5], s[6]);
  } else {                       // Ford form: decimal block and line
    for (int i = 3; i < 7; i++)
      if (!isdigit((unsigned char)s[i])) return false;
    blk = (s[3] - '0') * 10 + (s[4] - '0');
    ln = (s[5] - '0') * 10 + (s[6] - '0');
  }
  if (blk <= 0 || ln <= 0 || blk > 99 || ln > 99) return false;
  int bytes = (h - 7) / 2;
  if (bytes - 1 > AB_LINE_BYTES) return false;
  uint8_t tmp[AB_LINE_BYTES + 1];
  for (int i = 0; i < bytes; i++) {
    int a = hexval(s[7 + 2 * i]), b = hexval(s[8 + 2 * i]);
    if (a < 0 || b < 0) return false;
    tmp[i] = (uint8_t)((a << 4) | b);
  }
  block = (uint8_t)blk;
  line = (uint8_t)ln;
  n = bytes - 1;
  memcpy(data, tmp, n);
  checksumOk = ab_checksum(addr, block, line, data, n) == tmp[n];
  return true;
}

uint32_t ab_get_bits(const AbBlock& b, int line, int startBit, int nbits) {
  uint32_t v = 0;
  int base = (line - 1) * AB_LINE_BYTES * 8 + startBit;
  for (int i = 0; i < nbits; i++) {
    int bit = base + i;
    int byte = bit / 8;
    uint8_t x = byte < b.len ? b.data[byte] : 0;
    v = (v << 1) | ((x >> (7 - bit % 8)) & 1);
  }
  return v;
}

void ab_set_bits(AbBlock& b, int line, int startBit, int nbits, uint32_t value) {
  int base = (line - 1) * AB_LINE_BYTES * 8 + startBit;
  for (int i = 0; i < nbits; i++) {
    int bit = base + i;
    int byte = bit / 8;
    if (byte >= b.len) return;
    uint8_t mask = (uint8_t)(1 << (7 - bit % 8));
    if ((value >> (nbits - 1 - i)) & 1) b.data[byte] |= mask;
    else b.data[byte] &= (uint8_t)~mask;
  }
}

int ab_apply_lines(AbModule& m, const char* const* lines, int count) {
  int applied = 0;
  for (int i = 0; i < count; i++) {
    if (!lines[i] || !lines[i][0]) continue;
    uint16_t addr = 0;
    uint8_t block = 0, line = 0;
    uint8_t data[AB_LINE_BYTES + 1];
    int n = 0;
    bool ck = false;
    if (!ab_parse_line(lines[i], addr, block, line, data, n, ck)) continue;
    if (addr != m.addr) continue;          // line is for another module
    AbBlock* b = m.find(block);
    if (!b) continue;                      // block not present on this module
    int off = (line - 1) * AB_LINE_BYTES;
    if (off < 0 || off + n > b->len) continue;  // line out of range for this block
    memcpy(b->data + off, data, n);        // checksum recomputed by ab_write/format
    applied++;
  }
  return applied;
}

size_t ab_export(const AbModule& m, char* out, size_t cap) {
  size_t o = 0;
  for (int i = 0; i < m.count && o + 64 < cap; i++) {
    const AbBlock& b = m.blocks[i];
    o += snprintf(out + o, cap - o, ";Block %d\r\n", b.block);
    for (int l = 1; l <= ab_line_count(b) && o + 40 < cap; l++) {
      int n = ab_line_len(b, l);
      const uint8_t* d = b.data + (l - 1) * AB_LINE_BYTES;
      o += snprintf(out + o, cap - o, "%03X%c%X%c%X", m.addr, 'G' + (b.block >> 4), b.block & 0xF, 'G' + (l >> 4), l & 0xF);
      for (int k = 0; k < n; k++) o += snprintf(out + o, cap - o, "%02X", d[k]);
      o += snprintf(out + o, cap - o, "%02X\r\n", ab_checksum(m.addr, b.block, (uint8_t)l, d, n));
    }
  }
  out[o] = 0;
  return o;
}

int ab_import(const char* text, AbModule& m, bool keepOrig) {
  int lines = 0;
  if (!keepOrig) { m.count = 0; m.loaded = false; }
  const char* p = text;
  while (*p) {
    const char* e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    char row[96];
    if (len < sizeof(row)) {
      memcpy(row, p, len);
      row[len] = 0;
      uint16_t addr; uint8_t blk, line; uint8_t d[AB_LINE_BYTES]; int n; bool ok;
      if (ab_parse_line(row, addr, blk, line, d, n, ok)) {
        if (!ok) return -2;                       // corrupted line: refuse the whole file
        if (m.addr == 0) m.addr = addr;
        if (addr != m.addr) return -3;            // file is for another module
        AbBlock* b = m.find(blk);
        if (!b) {
          if (keepOrig || m.count >= AB_MAX_BLOCKS) return -4;  // layout differs from the module
          b = &m.blocks[m.count++];
          *b = AbBlock();
          b->block = blk;
          memset(b->data, 0, sizeof(b->data));
          memset(b->orig, 0, sizeof(b->orig));
        }
        int off = (line - 1) * AB_LINE_BYTES;
        if (off + n > AB_MAX_BLOCK_LEN) return -4;
        if (keepOrig && off + n > b->len) return -4;
        memcpy(b->data + off, d, n);
        if (!keepOrig) {
          memcpy(b->orig + off, d, n);
          if (off + n > b->len) b->len = (uint8_t)(off + n);
        }
        lines++;
      }
    }
    if (!e) break;
    p = e + 1;
  }
  if (!keepOrig && lines) m.loaded = true;
  return lines;
}


int ab_import_ford_xml(const char* xml, AbModule& m, uint16_t targetAddr) {
  if (targetAddr == 0) targetAddr = m.addr;  // 0 still allowed: adopt the first module
  // Build a FORScan-style text buffer of just the target module's lines, then
  // reuse ab_import so there is one parse/validate path.
  static char text[AB_MAX_BLOCKS * 64];
  size_t o = 0;
  const char* p = xml;
  while ((p = strstr(p, "LABEL=\"")) != nullptr) {
    p += 7;
    const char* q = strchr(p, '"');
    if (!q) break;
    char label[16];
    size_t ll = (size_t)(q - p);
    const char* dataEnd = strstr(q, "</DATA>");
    // Only MMM-BB-LL labels (9 chars, hex-dash-dec-dash-dec). Others (e.g. "PCM 1") are skipped.
    bool shaped = ll == 9 && p[3] == 0x2D && p[6] == 0x2D;
    if (shaped && ll < sizeof(label)) {
      memcpy(label, p, ll);
      label[ll] = 0;
      uint16_t addr = (uint16_t)strtoul(label, nullptr, 16);
      if (targetAddr == 0) targetAddr = addr;
      if (addr == targetAddr) {
        char hex[48];
        int h = 0;
        const char* c = q;
        while ((c = strstr(c, "<CODE")) != nullptr && (!dataEnd || c < dataEnd)) {
          c += 5;
          if (*c == '>') {
            c++;
            while (*c && *c != '<' && h < (int)sizeof(hex) - 1)
              if (isxdigit((unsigned char)*c)) hex[h++] = *c++; else c++;
          }  // "<CODE />" (self-closing, empty) contributes nothing
        }
        hex[h] = 0;
        if (h >= 2 && o + 20 + h < sizeof(text)) {
          o += snprintf(text + o, sizeof(text) - o, "%.3s-%.2s-%.2s %s\n", label, label + 4, label + 7, hex);
        }
      }
      p = dataEnd ? dataEnd : q;
    } else {
      p = q;
    }
  }
  text[o] = 0;
  if (o == 0) return -3;  // no lines for this module
  m.addr = targetAddr;
  return ab_import(text, m, false);
}

int ab_read_module(IUdsTransport& t, uint16_t addr, AbModule& out, AbProgressFn cb, void* user) {
  out.addr = addr;
  out.count = 0;
  out.loaded = false;
  int misses = 0;
  int lastErr = FAB_ERR_TIMEOUT;
  bool anyAnswer = false;
  for (int blk = 1; blk <= AB_MAX_BLOCKS && misses < 4; blk++) {
    if (cb) {
      char msg[40];
      snprintf(msg, sizeof(msg), "Reading %03X block %02d", addr, blk);
      cb(blk * 100 / AB_MAX_BLOCKS, msg, user);
    }
    AbBlock& b = out.blocks[out.count];
    UdsReply r = uds_read_did(t, addr, ab_did_for_block((uint8_t)blk), b.data, AB_MAX_BLOCK_LEN, 1000);
    if (r.len == FAB_ERR_NRC) anyAnswer = true;
    if (!r.ok() || r.len == 0) {
      lastErr = r.len;
      // A dead module / dead link: give up immediately instead of timing out 4 times.
      if (r.len != FAB_ERR_NRC && !anyAnswer && blk >= 2) return r.len;
      misses++;
      continue;
    }
    anyAnswer = true;
    misses = 0;
    b.block = (uint8_t)blk;
    b.len = (uint8_t)r.len;
    memcpy(b.orig, b.data, b.len);
    out.count++;
  }
  if (out.count == 0) return anyAnswer ? FAB_ERR_NRC : lastErr;
  out.loaded = true;
  return out.count;
}

AbWriteResult ab_write_module(IUdsTransport& t, AbModule& m, bool resetAfter, AbProgressFn cb, void* user) {
  AbWriteResult res;
  int total = m.dirtyCount();
  if (total == 0) return res;
  UdsReply s = uds_session(t, m.addr, 0x03);
  if (!s.ok()) { res.error = s; res.failedBlock = -1; return res; }
  // Unlock security access up front. Many modules accept as-built writes without
  // it; those that don't would answer NRC 0x33, so we also retry after unlocking.
  bool unlocked = uds_unlock_for_write(t, m.addr);
  for (int i = 0; i < m.count; i++) {
    AbBlock& b = m.blocks[i];
    if (!b.dirty()) continue;
    if (cb) {
      char msg[40];
      snprintf(msg, sizeof(msg), "Writing %03X block %02d", m.addr, b.block);
      cb(res.written * 100 / total, msg, user);
    }
    uint16_t did = ab_did_for_block(b.block);
    UdsReply w = uds_write_did(t, m.addr, did, b.data, b.len);
    if (w.len == FAB_ERR_NRC && w.nrc == 0x33 && !unlocked) {
      unlocked = uds_unlock_for_write(t, m.addr);  // locked: unlock once, then retry this block
      if (unlocked) w = uds_write_did(t, m.addr, did, b.data, b.len);
    }
    if (!w.ok()) { res.error = w; res.failedBlock = b.block; break; }
    uint8_t back[AB_MAX_BLOCK_LEN];
    UdsReply r = uds_read_did(t, m.addr, did, back, sizeof(back), 1500);
    if (!r.ok()) { res.error = r; res.failedBlock = b.block; break; }
    if (r.len != b.len || memcmp(back, b.data, b.len) != 0) {
      res.error.len = FAB_ERR_VERIFY;
      res.failedBlock = b.block;
      memcpy(b.orig, back, r.len < b.len ? r.len : b.len);  // show what the module really holds
      break;
    }
    memcpy(b.orig, b.data, b.len);
    res.written++;
  }
  if (res.written > 0 && resetAfter) {
    uds_ecu_reset(t, m.addr);  // modules apply new configuration after a reset
    fab_delay_ms(1500);
  } else {
    uds_session(t, m.addr, 0x01);
  }
  if (cb) cb(100, res.failedBlock ? "Write stopped" : "Write complete", user);
  return res;
}
