// Firmware image filter for OTA uploads/downloads.
//
// Our builds come in three shapes:
//   *_app_0x10000.bin     the app image itself              (app at offset 0)
//   *_update_0xe000.bin   otadata (8 KB) + app               (app at offset 0x2000)
//   *_full_0x0.bin        bootloader + partitions + app      (app at offset 0x10000)
// OTA must write ONLY the app. This filter finds the app inside whichever file it is fed
// (by the 0xE9 image magic AND the esp_app_desc_t magic 0xABCD5432 at +32, so an S3
// bootloader - which also starts with 0xE9 - is never mistaken for the app) and passes
// just the app bytes to the sink. Header-only and host-testable; shared by tablet + dongle.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

class FwImageFilter {
 public:
  enum State : uint8_t { Searching, Passing, Failed };

  void reset() { pos_ = 0; state_ = Searching; skip_ = 0; for (auto& c : cand_) c.got = 0; }
  State state() const { return state_; }
  uint32_t skip() const { return skip_; }        // offset of the app inside the file
  uint32_t passed() const { return passed_; }

  // Feed the next chunk. sink(data, len) receives app bytes; return false from the sink to
  // abort. Returns false on failure (no app found, or sink error).
  template <typename Sink>
  bool feed(const uint8_t* d, size_t n, Sink sink) {
    if (state_ == Failed) return false;
    if (state_ == Passing) { pos_ += n; passed_ += n; return sink(d, n) ? true : (state_ = Failed, false); }
    // Searching: capture the first 36 bytes at each candidate offset as they stream past.
    for (size_t i = 0; i < n; i++) {
      const uint32_t at = pos_ + (uint32_t)i;
      for (auto& c : cand_) {
        if (at >= c.off && at < c.off + 36 && c.got == at - c.off) c.hdr[c.got++] = d[i];
        if (c.got == 36 && at == c.off + 35) {
          if (is_app(c.hdr)) {
            // Found: emit the captured header, then the remainder of this chunk.
            state_ = Passing;
            skip_ = c.off;
            passed_ = 0;
            pos_ = at + 1;
            if (!sink(c.hdr, 36)) { state_ = Failed; return false; }
            passed_ += 36;
            const size_t rest = n - (i + 1);
            if (rest) {
              if (!sink(d + i + 1, rest)) { state_ = Failed; return false; }
              passed_ += rest;
              pos_ += rest;
            }
            return true;
          }
        }
      }
      if (at >= kLast + 36) { state_ = Failed; return false; }  // past every candidate
    }
    pos_ += n;
    return true;
  }

  // True once the whole file has been seen and an app was found.
  bool ok() const { return state_ == Passing; }

  static bool is_app(const uint8_t* h) {
    return h[0] == 0xE9 && h[32] == 0x32 && h[33] == 0x54 && h[34] == 0xCD && h[35] == 0xAB;
  }

 private:
  struct Cand { uint32_t off; uint8_t hdr[36]; uint8_t got; };
  static constexpr uint32_t kLast = 0x10000;
  Cand cand_[3] = {{0, {0}, 0}, {0x2000, {0}, 0}, {0x10000, {0}, 0}};
  uint32_t pos_ = 0, skip_ = 0, passed_ = 0;
  State state_ = Searching;
};
