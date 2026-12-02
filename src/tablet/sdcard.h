// microSD card on the Waveshare board. SPI on GPIO11/12/13; chip-select is on the
// CH422G expander (EXIO4, active-low), so it is asserted once and held - the SD
// card is the only device on this SPI bus. Read/write/list helpers for as-built
// files, extra databases and theme files. SD access can briefly flicker the RGB
// panel, so it is only done at boot and on explicit save/restore, never per-frame.
#pragma once
#include <stddef.h>
#include <stdint.h>

bool sd_begin();               // mount; safe to call again (re-mount)
bool sd_present();             // mounted with a card
bool sd_exists(const char* path);  // true if the file/dir exists on the card
uint64_t sd_size_mb();         // card size in MB (0 if none)

char* sd_read(const char* path);                       // malloc'd, NUL-terminated, or nullptr
long sd_file_size(const char* path);                   // bytes, or -1 if missing / no card
bool sd_append(const char* path, const char* data, size_t len);
bool sd_write(const char* path, const char* data, size_t len);  // creates parent dirs
// Newline-separated full paths under `dir` whose name ends with one of the
// comma-separated extensions in `exts` (e.g. ".abt,.ab"). Returns the count.
int sd_list(const char* dir, const char* exts, char* out, size_t cap);
