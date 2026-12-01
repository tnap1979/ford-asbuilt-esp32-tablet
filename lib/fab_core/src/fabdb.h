// On-device as-built feature database (.fabdb): a plain-text table that names
// the nibbles of each as-built line and their known values. Built on a PC by
// tools/build_fabdb.py. The loader parses the file in place, so the whole
// database costs one allocation (kept in PSRAM on the tablet).
//
//   D|slug|title|ADDR
//   F|block|line|startNibble|nibbleCount|category|title
//   V|HEXKEY|label          (zero or more, belong to the preceding F)
//   N|notes                 (optional, belongs to the preceding F)
#pragma once
#include "asbuilt.h"
#include <cstddef>
#include <vector>

struct AbValue {
  const char* key;    // hex digits, same length as the field
  const char* label;
};
struct AbFeature {
  uint8_t block, line, startNib, nNib;
  const char* category;
  const char* title;
  const char* notes;
  uint32_t firstVal;
  uint16_t valCount;
};

// A big database (e.g. IPC) parses into thousands of these entries. On the tablet that
// storage goes in PSRAM, not the scarce internal RAM -- loading a large DB into internal
// RAM exhausts it and panics. The host sim just uses the default allocator.
#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
template <class T>
struct PsramAlloc {
  using value_type = T;
  PsramAlloc() noexcept {}
  template <class U> PsramAlloc(const PsramAlloc<U>&) noexcept {}
  T* allocate(std::size_t n) {
    void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);  // fall back to internal
    return static_cast<T*>(p);
  }
  void deallocate(T* p, std::size_t) noexcept { heap_caps_free(p); }
};
template <class A, class B> bool operator==(const PsramAlloc<A>&, const PsramAlloc<B>&) noexcept { return true; }
template <class A, class B> bool operator!=(const PsramAlloc<A>&, const PsramAlloc<B>&) noexcept { return false; }
template <class T> using FabAlloc = PsramAlloc<T>;
#else
template <class T> using FabAlloc = std::allocator<T>;
#endif
using FeatVec = std::vector<AbFeature, FabAlloc<AbFeature>>;
using ValVec = std::vector<AbValue, FabAlloc<AbValue>>;

class AbDb {
 public:
  ~AbDb() { clear(); }
  // Takes ownership of `blob` (malloc'ed, NUL-terminated file contents).
  bool load(char* blob);
  void clear();
  bool loaded() const { return blob_ != nullptr; }
  const char* title() const { return title_; }
  const char* slug() const { return slug_; }
  uint16_t addr() const { return addr_; }
  const FeatVec& features() const { return feats_; }
  const AbValue& value(const AbFeature& f, int i) const { return vals_[f.firstVal + i]; }
  // Label of the value currently set in `b`, or nullptr when it is not a listed value.
  const char* currentLabel(const AbFeature& f, const AbBlock& b) const;
 private:
  char* blob_ = nullptr;
  const char* title_ = "";
  const char* slug_ = "";
  uint16_t addr_ = 0;
  FeatVec feats_;
  ValVec vals_;
};

// Field helpers (nibble addressed, nibble 0 = high nibble of the line's first byte).
void ab_field_hex(const AbBlock& b, const AbFeature& f, char* out, size_t cap);
bool ab_field_set_hex(AbBlock& b, const AbFeature& f, const char* hex);

// index.txt rows: slug|title|ADDR|featureCount|yearFrom|yearTo
struct AbDbIndexRow {
  char slug[56];
  char title[64];
  uint16_t addr;
  uint16_t count;
  uint16_t yearFrom, yearTo;  // 0 = not stated
  uint8_t source;             // 0 = internal filesystem, 1 = SD card
};
int fabdb_parse_index(const char* text, AbDbIndexRow* rows, int maxRows);
// Best default for a module address and model year; -1 when none match the address.
int fabdb_pick(const AbDbIndexRow* rows, int n, uint16_t addr, uint16_t year);
