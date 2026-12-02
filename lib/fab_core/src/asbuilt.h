// Ford as-built (module configuration) model.
//
// An as-built address is MMM-BB-LL: module CAN address (hex), block and line
// (both written in decimal). Each block is one UDS data identifier,
// DID = 0xDE00 + (BB - 1). The DID payload is shown as lines of 5 data bytes; the
// trailing byte printed on each line is a checksum that exists only in the text
// form and is never sent to the module:
//   checksum = (addr_hi + addr_lo + bcd(block) + bcd(line) + sum(data bytes)) & 0xFF
// where bcd(12) = 0x12, i.e. the decimal digits read as hex. Verified against
// FORScan .abt backups and Ford .ab files.
//
// Two text forms are understood:
//   Ford / forum style : 726-12-01 0133 0787 2022
//   FORScan .abt       : 726GCG1013307872022   (block and line as hex bytes whose
//                        high nibble is written as a letter starting at 'G')
#pragma once
#include "uds.h"
#include <stddef.h>
#include <stdint.h>

#define AB_MAX_BLOCKS 99   // body modules expose well over 48 blocks
#define AB_MAX_BLOCK_LEN 128   // PCM blocks are 128 bytes (2017 Fusion 7E0 DE00/DE01)
#define AB_LINE_BYTES 5
// Worst-case size of ab_export() text for one module: per block a ";Block N" header
// plus ceil(len/5) lines of ~22 chars ("7E0G1G1" + 10 hex + checksum + CRLF).
// ab_export() stops silently when its buffer fills, so callers must size for this.
#define AB_EXPORT_MAX (AB_MAX_BLOCKS * (16 + ((AB_MAX_BLOCK_LEN + AB_LINE_BYTES - 1) / AB_LINE_BYTES) * 24))

struct AbBlock {
  uint8_t block = 0;                 // 1-based block number (BB)
  uint8_t len = 0;                   // bytes in the DID
  uint8_t data[AB_MAX_BLOCK_LEN];    // working copy (edited)
  uint8_t orig[AB_MAX_BLOCK_LEN];    // as read from the module
  bool dirty() const;
};

struct AbModule {
  uint16_t addr = 0;
  int count = 0;
  bool loaded = false;
  AbBlock blocks[AB_MAX_BLOCKS];
  int dirtyCount() const;
  AbBlock* find(uint8_t block);
  void revert();
};

inline uint16_t ab_did_for_block(uint8_t block) { return (uint16_t)(0xDE00 + block - 1); }
int ab_line_count(const AbBlock& b);
int ab_line_len(const AbBlock& b, int line);  // line is 1-based

// Apply FORScan-style as-built lines (e.g. "720-01-01 CF27 7E68 F6FB") to a loaded
// module in memory, overwriting the matching block/line bytes in each block's working
// copy. Lines whose address doesn't match m.addr, or whose block/line isn't present on
// this module, are skipped. The text checksum is recomputed on write, so it's advisory
// here. Returns the number of lines actually applied.
int ab_apply_lines(AbModule& m, const char* const* lines, int count);
uint8_t ab_checksum(uint16_t addr, uint8_t block, uint8_t line, const uint8_t* data, int n);
// "720-01-01 EA20 BE82 6DE0"
void ab_format_line(uint16_t addr, const AbBlock& b, int line, char* out, size_t cap);
void ab_format_addr(uint16_t addr, uint8_t block, uint8_t line, char* out, size_t cap);
// Parses one text line. Accepts spaces/dashes anywhere. checksumOk reports whether
// the trailing byte matched.
bool ab_parse_line(const char* text, uint16_t& addr, uint8_t& block, uint8_t& line,
                   uint8_t* data, int& n, bool& checksumOk);

// Bit fields inside a line: bit 0 is the most significant bit of the line's first byte.
uint32_t ab_get_bits(const AbBlock& b, int line, int startBit, int nbits);
void ab_set_bits(AbBlock& b, int line, int startBit, int nbits, uint32_t value);

// Text backup in FORScan .abt format (";Block N" + G-form lines, CRLF), so the
// file can be loaded by FORScan as well. Returns bytes written.
size_t ab_export(const AbModule& m, char* out, size_t cap);
// Loads a text backup into `m` as the *working* copy (orig is left untouched when
// keepOrig is true so the result shows up as pending edits). Returns lines read or <0.
int ab_import(const char* text, AbModule& m, bool keepOrig);

// Imports a Ford/Motorcraft .ab (XML) file: the <DATA LABEL="MMM-BB-LL"> blocks
// whose module address matches `targetAddr` (or m.addr, or the first one seen when
// both are 0) are loaded as a fresh module. The concatenated <CODE> words already
// include the line checksum, so they validate like a FORScan backup.
// Returns lines imported (>0) or a negative error as ab_import.
int ab_import_ford_xml(const char* xml, AbModule& m, uint16_t targetAddr);

// --- Vehicle operations -----------------------------------------------------
typedef void (*AbProgressFn)(int pct, const char* text, void* user);

// Reads every as-built block the module exposes. Returns block count or FabErr.
int ab_read_module(IUdsTransport& t, uint16_t addr, AbModule& out, AbProgressFn cb, void* user);

struct AbWriteResult {
  int written = 0;       // blocks written and verified
  int failedBlock = 0;   // block number that failed (0 = none)
  UdsReply error;        // failure detail
};
// Writes only the changed blocks: extended session -> write -> read back -> compare.
// Stops at the first failure. On success `orig` is updated to match `data`.
AbWriteResult ab_write_module(IUdsTransport& t, AbModule& m, bool resetAfter, AbProgressFn cb, void* user);
