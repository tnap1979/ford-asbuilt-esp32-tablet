#include "periph_sd.h"
#include <SPI.h>
#include <SD.h>

static bool       s_ok = false;
static uint64_t   s_sizeMb = 0;
static SPIClass   s_spi(VSPI);

bool sdp_begin() {
    s_ok = false;
    s_spi.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
    // Start conservative (SD cards must init slow); SD lib raises the clock after.
    if (!SD.begin(SD_CS_PIN, s_spi, 10000000)) return false;
    uint8_t type = SD.cardType();
    if (type == CARD_NONE) return false;
    s_sizeMb = SD.cardSize() / (1024ULL * 1024ULL);
    if (!SD.exists("/fab")) SD.mkdir("/fab");
    s_ok = true;
    return true;
}

bool sdp_ok() { return s_ok; }
uint64_t sdp_size_mb() { return s_sizeMb; }

bool sdp_append(const char* path, const char* line) {
    if (!s_ok) return false;
    File f = SD.open(path, FILE_APPEND);
    if (!f) return false;
    f.println(line);
    f.close();
    return true;
}

// Append a whole pre-built block (many lines already separated by '\n') in a
// SINGLE open/close. Used by the black-box flush so dumping hundreds of frames
// costs one FAT update instead of one per line.
bool sdp_append_block(const char* path, const char* buf, size_t len) {
    if (!s_ok || !buf || !len) return false;
    File f = SD.open(path, FILE_APPEND);
    if (!f) return false;
    size_t w = f.write((const uint8_t*)buf, len);
    f.close();
    return w == len;
}

int sdp_read(const char* path, char* buf, int cap) {
    if (!s_ok || cap <= 0) return -1;
    File f = SD.open(path, FILE_READ);
    if (!f) return -1;
    int n = 0;
    while (f.available() && n < cap - 1) buf[n++] = (char)f.read();
    buf[n] = 0;
    f.close();
    return n;
}
