#include "reports.h"
#include "app.h"
#include "fab_log.h"
#include "fab_platform.h"
#include "vehicle_db.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void hexbytes(const uint8_t* d, int n, char* out, size_t cap) {
  size_t o = 0;
  out[0] = 0;
  for (int i = 0; i < n && o + 3 < cap; i++) o += snprintf(out + o, cap - o, "%02X", d[i]);
}

// "0A1B 2C3D 4E" the way FORScan shows a line.
static void fmt_line_hex(const uint8_t* d, int n, char* out, size_t cap) {
  size_t o = 0;
  out[0] = 0;
  for (int i = 0; i < n && o + 4 < cap; i++) o += snprintf(out + o, cap - o, "%s%02X", (i && i % 2 == 0) ? " " : "", d[i]);
}

std::string report_find_factory(const char* vin) {
  if (!vin || !vin[0]) return "";
  char p[64];
  snprintf(p, sizeof(p), "/factory/%s.ab", vin);
  if (plat_sd_exists(p)) return p;
  snprintf(p, sizeof(p), "/asbuilt/%s.ab", vin);
  if (plat_sd_exists(p)) return p;
  // Any .ab in /factory or /asbuilt whose name contains the VIN (any case).
  std::unique_ptr<char[]> list(new char[4096]);
  const char* dirs[] = {"/factory", "/asbuilt"};
  for (const char* d : dirs) {
    if (plat_list_sd(d, ".ab", list.get(), 4096) <= 0) continue;
    for (char* line = strtok(list.get(), "\n"); line; line = strtok(nullptr, "\n")) {
      if (strstr(line, vin)) return line;
    }
  }
  return "";
}

// Decode which database features differ between two versions of one line.
static std::string decode_line(const AbDb* db, const AbBlock& liveB, const AbBlock& factB, uint8_t line) {
  if (!db || !db->loaded()) return "";
  std::string out;
  for (const AbFeature& f : db->features()) {
    if (f.block != liveB.block || f.line != line) continue;
    char lv[16], fv[16];
    ab_field_hex(liveB, f, lv, sizeof(lv));
    ab_field_hex(factB, f, fv, sizeof(fv));
    if (!strcmp(lv, fv)) continue;
    const char* ll = db->currentLabel(f, liveB);
    const char* fl = db->currentLabel(f, factB);
    char buf[320];
    snprintf(buf, sizeof(buf), "%s: factory \"%s\" -> now \"%s\"", f.title ? f.title : "?",
             fl ? fl : fv, ll ? ll : lv);
    if (!out.empty()) out += "\n";
    out += buf;
  }
  return out;
}

void report_factory_diff(IUdsTransport& t, const char* vin, uint16_t year, const AbDbIndexRow* dbRows,
                         int dbCount, ReportProgress prog, DiffResult& out) {
  out = DiffResult();
  out.factoryFile = report_find_factory(vin);
  if (out.factoryFile.empty()) {
    out.error = std::string("No factory as-built file for ") + (vin && vin[0] ? vin : "this VIN") +
                " on the SD card. Put <VIN>.ab (from motorcraftservice.com) in /factory.";
    return;
  }
  char sdpath[80];
  snprintf(sdpath, sizeof(sdpath), "/sd%s", out.factoryFile.c_str());
  char* xml = plat_read_file(sdpath);
  if (!xml) { out.error = "Could not read " + out.factoryFile; return; }

  for (int i = 0; i < kModuleDefCount; i++) {
    const ModuleDef& d = kModuleDefs[i];
    auto fact = std::make_shared<AbModule>();
    if (ab_import_ford_xml(xml, *fact, d.addr) <= 0 || fact->count == 0) continue;  // no factory data
    char msg[64];
    snprintf(msg, sizeof(msg), "Comparing %s (%03X) with factory...", d.tag, d.addr);
    if (prog) prog(2 + i * 90 / kModuleDefCount, msg);
    DiffModule dm;
    dm.addr = d.addr; dm.tag = d.tag; dm.name = d.name; dm.fact = fact;
    UdsReply pr = uds_tester_present(t, d.addr, 150);
    if (pr.len == FAB_ERR_LINK) { free(xml); out.error = "Link to the vehicle dropped"; return; }
    if (pr.ok() || pr.len == FAB_ERR_NRC) {
      auto live = std::make_shared<AbModule>();
      if (ab_read_module(t, d.addr, *live, nullptr, nullptr) > 0) { dm.readOk = true; dm.live = live; }
    }
    if (dm.readOk) {
      // Feature database for this module (optional - raw hex differences are still listed).
      AbDb* db = nullptr;
      int di = fabdb_pick(dbRows, dbCount, d.addr, year);
      if (di >= 0) {
        char p[112];
        snprintf(p, sizeof(p), "%s/db/%s.fabdb", dbRows[di].source ? "/sd" : "", dbRows[di].slug);
        char* blob = plat_read_file(p);
        if (blob) { db = new AbDb(); if (!db->load(blob)) { delete db; db = nullptr; } }
      }
      for (int b = 0; b < fact->count; b++) {
        const AbBlock& fb = fact->blocks[b];
        const AbBlock* lb = dm.live->find(fb.block);
        if (!lb) continue;
        int nl = ab_line_count(fb);
        for (int ln = 1; ln <= nl; ln++) {
          int fl = ab_line_len(fb, ln), ll = ab_line_len(*lb, ln);
          int off = (ln - 1) * AB_LINE_BYTES;
          dm.lines++;
          if (fl == ll && !memcmp(fb.data + off, lb->data + off, fl)) continue;
          DiffLine dl;
          dl.addr = d.addr; dl.block = fb.block; dl.line = (uint8_t)ln;
          dl.len = (uint8_t)(fl < ll ? fl : ll);
          memset(dl.live, 0, sizeof(dl.live)); memset(dl.fact, 0, sizeof(dl.fact));
          memcpy(dl.live, lb->data + off, ll > AB_LINE_BYTES ? AB_LINE_BYTES : ll);
          memcpy(dl.fact, fb.data + off, fl > AB_LINE_BYTES ? AB_LINE_BYTES : fl);
          dl.meaning = decode_line(db, *lb, fb, (uint8_t)ln);
          out.lines.push_back(dl);
        }
      }
      delete db;
    }
    out.modules.push_back(dm);
  }
  free(xml);
  if (out.modules.empty()) { out.error = "The factory file has no as-built data for any module this " DEV_NAME " knows"; return; }

  // Text report on SD.
  std::string r;
  char b[400], when[32];
  plat_time_str(when, sizeof(when));
  int read = 0, diffMods = 0;
  for (auto& m : out.modules) read += m.readOk;
  snprintf(b, sizeof(b), "FACTORY AS-BUILT COMPARISON\r\nVIN: %s\r\nDate: %s\r\nFactory file: %s\r\n"
                         "Modules with factory data: %d, read from the car: %d\r\nDifferent lines: %d\r\n\r\n",
           vin, when, out.factoryFile.c_str(), (int)out.modules.size(), read, (int)out.lines.size());
  r += b;
  for (auto& m : out.modules) {
    int n = 0;
    for (auto& l : out.lines) n += l.addr == m.addr;
    if (!m.readOk) { snprintf(b, sizeof(b), "[%03X %s] not answering - not compared\r\n", m.addr, m.tag); r += b; continue; }
    if (!n) continue;
    diffMods++;
    snprintf(b, sizeof(b), "[%03X %s - %s] %d of %d lines differ from factory\r\n", m.addr, m.tag, m.name, n, m.lines);
    r += b;
    for (auto& l : out.lines) {
      if (l.addr != m.addr) continue;
      char a[24], lv[24], fv[24];
      ab_format_addr(l.addr, l.block, l.line, a, sizeof(a));
      fmt_line_hex(l.live, l.len, lv, sizeof(lv));
      fmt_line_hex(l.fact, l.len, fv, sizeof(fv));
      snprintf(b, sizeof(b), "  %s   now %-14s  factory %s\r\n", a, lv, fv);
      r += b;
      if (!l.meaning.empty()) {
        std::string m2 = l.meaning;
        size_t p = 0;
        while ((p = m2.find('\n', p)) != std::string::npos) { m2.replace(p, 1, "\r\n      - "); p += 10; }
        r += "      - " + m2 + "\r\n";
      }
    }
    r += "\r\n";
  }
  if (!diffMods) r += "Every module that answered matches its factory configuration.\r\n";
  char path[80];
  for (int n = 1; n < 1000; n++) {
    snprintf(path, sizeof(path), "/reports/factory_%s_%03d.txt", vin, n);
    if (!plat_sd_exists(path)) break;
  }
  if (plat_write_sd(path, r.c_str(), r.size())) out.reportPath = path;
  out.ok = true;
  (void)hexbytes;
}

// -----------------------------------------------------------------------------------------
void report_history_append(const char* vin, uint16_t addr, const char* tag, const char* code, uint8_t status,
                           const char* desc) {
  if (!plat_sd_present()) return;
  const char* path = "/dtc/history.csv";
  if (!plat_sd_exists(path)) {
    const char* hdr = "time,vin,module,tag,code,status,confirmed,description\r\n";
    plat_write_sd(path, hdr, strlen(hdr));
  }
  char when[32], line[256];
  plat_time_str(when, sizeof(when));
  snprintf(line, sizeof(line), "%s,%s,%03X,%s,%s,%02X,%s,\"%s\"\r\n", when, vin && vin[0] ? vin : "?", addr, tag, code,
           status, dtc_confirmed(status) ? "yes" : "no", desc ? desc : "");
  plat_append_sd(path, line, strlen(line));
}

// -----------------------------------------------------------------------------------------
void report_health(IUdsTransport& t, const char* vin, const char* vehicle, const char* batteryNote,
                   ReportProgress prog, HealthResult& out) {
  out = HealthResult();
  std::string r, faults, parts;
  char b[400], when[32];
  plat_time_str(when, sizeof(when));
  int present = 0, faultCount = 0, backups = 0;
  std::unique_ptr<char[]> abtHeap(new char[AB_EXPORT_MAX]);   // > 4 KB -> PSRAM on the tablet
  char* abtBuf = abtHeap.get();
  for (int i = 0; i < kModuleDefCount; i++) {
    const ModuleDef& d = kModuleDefs[i];
    char msg[64];
    snprintf(msg, sizeof(msg), "Checking %s (%03X)...", d.tag, d.addr);
    if (prog) prog(2 + i * 85 / kModuleDefCount, msg);
    UdsReply pr = uds_tester_present(t, d.addr, 150);
    if (pr.len == FAB_ERR_LINK) { out.error = "Link to the vehicle dropped"; return; }
    if (!pr.ok() && pr.len != FAB_ERR_NRC) continue;
    present++;
    char sw[28] = "", hw[28] = "";
    uds_read_ascii(t, d.addr, 0xF188, sw, sizeof(sw));
    if (!uds_read_ascii(t, d.addr, 0xF113, hw, sizeof(hw))) uds_read_ascii(t, d.addr, 0xF111, hw, sizeof(hw));
    snprintf(b, sizeof(b), "  %03X %-6s %-46s sw %-18s hw %s\r\n", d.addr, d.tag, d.name, sw, hw);
    parts += b;
    // Fault codes
    DtcCode codes[MAX_DTC_PER_MOD];
    int n = uds_read_dtcs(t, d.addr, 0xFF, codes, MAX_DTC_PER_MOD);
    for (int k = 0; k < n; k++) {
      char cs[16];
      dtc_format(codes[k], cs, sizeof(cs));
      const char* desc = dtc_describe(codes[k]);
      snprintf(b, sizeof(b), "  %03X %-6s %-9s %s%s  %s\r\n", d.addr, d.tag, cs,
               dtc_confirmed(codes[k].status) ? "stored" : "pending",
               dtc_mil_on(codes[k].status) ? " +MIL" : "", desc ? desc : "");
      faults += b;
      report_history_append(vin, d.addr, d.tag, cs, codes[k].status, desc);
      faultCount++;
    }
    // As-built backup
    AbModule* m = new AbModule();
    if (ab_read_module(t, d.addr, *m, nullptr, nullptr) > 0) {
      size_t len = ab_export(*m, abtBuf, AB_EXPORT_MAX);
      char name[48], path[96];
      snprintf(name, sizeof(name), "%s_%03X_health", vin && vin[0] ? vin : "NOVIN", d.addr);
      if (len && plat_save_file(name, abtBuf, len, path, sizeof(path))) backups++;
    }
    delete m;
  }
  if (prog) prog(90, "Checking odometer agreement...");
  // Odometer from every module that reports one.
  std::string odo;
  long vals[4] = {-1, -1, -1, -1};
  {
    uint16_t did = 0; uint8_t scale = 0;
    long km = uds_read_odometer_km(t, &did, 1000, &scale);
    if (km > 0 && (did == 0x404C || did == 0x1E00)) { vals[0] = km; snprintf(b, sizeof(b), "  Instrument cluster (720): %ld km\r\n", km); odo += b; }
    const uint16_t addrs[3] = {0x7E0, 0x726, 0x760};
    const char* names[3] = {"Engine computer (7E0)", "Body control (726)", "ABS (760)"};
    for (int k = 0; k < 3; k++) {
      uint8_t buf[8];
      UdsReply rr = uds_read_did(t, addrs[k], FAB_DID_TOTAL_DISTANCE, buf, sizeof(buf), 800);
      if (rr.ok() && rr.len >= 3 && rr.len <= 4) {
        uint32_t v = 0;
        for (int j = 0; j < rr.len; j++) v = (v << 8) | buf[j];
        if (v > 0 && v < 2000000UL) { vals[k + 1] = (long)v; snprintf(b, sizeof(b), "  %s: %lu km\r\n", names[k], (unsigned long)v); odo += b; }
      }
    }
  }
  long lo = -1, hi = -1;
  for (long v : vals) if (v > 0) { if (lo < 0 || v < lo) lo = v; if (hi < 0 || v > hi) hi = v; }
  out.odoAgree = (lo < 0) || (hi - lo) <= 20;   // within 20 km
  if (odo.empty()) odo = "  No module reported its mileage\r\n";
  else odo += out.odoAgree ? "  -> All readings agree (within 20 km)\r\n"
                           : "  -> MISMATCH: readings differ by more than 20 km (module swapped or altered?)\r\n";

  snprintf(b, sizeof(b), "VEHICLE HEALTH REPORT\r\n%s\r\nVIN: %s\r\nDate: %s\r\n\r\n", vehicle, vin, when);
  r += b;
  snprintf(b, sizeof(b), "SUMMARY\r\n  Modules answering: %d\r\n  Fault codes: %d\r\n  As-built backups saved: %d\r\n"
                         "  Odometer: %s\r\n  Battery: %s\r\n\r\n",
           present, faultCount, backups, out.odoAgree ? "consistent" : "MISMATCH", batteryNote);
  r += b;
  r += "FAULT CODES\r\n" + (faults.empty() ? std::string("  None\r\n") : faults) + "\r\n";
  r += "ODOMETER\r\n" + odo + "\r\n";
  r += "MODULES AND PART NUMBERS\r\n" + parts + "\r\n";
  r += "As-built backups are in /asbuilt (FORScan .abt format).\r\n";

  char path[80];
  for (int n = 1; n < 1000; n++) {
    snprintf(path, sizeof(path), "/reports/health_%s_%03d.txt", vin && vin[0] ? vin : "NOVIN", n);
    if (!plat_sd_exists(path)) break;
  }
  if (!plat_write_sd(path, r.c_str(), r.size())) { out.error = "Could not write the report to SD"; return; }
  out.reportPath = path;
  out.modules = present; out.faults = faultCount; out.backups = backups;
  snprintf(b, sizeof(b), "%d modules, %d fault code%s, %d backups, odometer %s", present, faultCount,
           faultCount == 1 ? "" : "s", backups, out.odoAgree ? "OK" : "MISMATCH");
  out.summary = b;
  out.ok = true;
}
