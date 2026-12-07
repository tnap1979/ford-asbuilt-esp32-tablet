#include "fab_store.h"
#include <stdio.h>
#include <string.h>

static fab_append_fn s_append = nullptr;
static fab_read_fn   s_read   = nullptr;
static fab_exists_fn s_exists = nullptr;
static fab_clock_fn  s_clock  = nullptr;
static char          s_dev[12] = "dev";

void fab_store_set_backend(fab_append_fn a, fab_read_fn r, fab_exists_fn e, const char* devtag) {
    s_append = a; s_read = r; s_exists = e;
    if (devtag) { strncpy(s_dev, devtag, sizeof(s_dev) - 1); s_dev[sizeof(s_dev) - 1] = 0; }
}
void fab_store_set_clock(fab_clock_fn f) { s_clock = f; }
bool fab_store_ready() { return s_append != nullptr; }
const char* fab_store_dev() { return s_dev; }

int fab_store_format(char* out, int cap, const char* fields) {
    uint32_t t = s_clock ? s_clock() : 0;
    return snprintf(out, cap, "{\"t\":%lu,\"dev\":\"%s\",\"v\":%d,%s}",
                    (unsigned long)t, s_dev, FAB_SCHEMA_VER, fields ? fields : "");
}

static void coll_path(const char* coll, char* out, int cap) {
    snprintf(out, cap, "/fab/%s.jsonl", coll);
}

bool fab_append(const char* coll, const char* fields) {
    if (!s_append || !coll) return false;
    char path[48]; coll_path(coll, path, sizeof(path));
    char line[320];
    fab_store_format(line, sizeof(line), fields);
    return s_append(path, line);
}

// Minimal JSON string escaping for the free-text message field.
static void esc(const char* in, char* out, int cap) {
    int o = 0;
    for (const char* p = in ? in : ""; *p && o < cap - 2; p++) {
        char c = *p;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if (c == '\n' || c == '\r' || c == '\t') { out[o++] = ' '; }
        else out[o++] = c;
    }
    out[o] = 0;
}

bool fab_log(const char* level, const char* tag, const char* msg) {
    char m[200]; esc(msg, m, sizeof(m));
    char f[256];
    snprintf(f, sizeof(f), "\"lvl\":\"%s\",\"tag\":\"%s\",\"msg\":\"%s\"",
             level ? level : "I", tag ? tag : "", m);
    return fab_append("events", f);
}

int fab_read(const char* coll, char* buf, int cap) {
    if (!s_read || !coll) return -1;
    char path[48]; coll_path(coll, path, sizeof(path));
    return s_read(path, buf, cap);
}
