#pragma once
#include <stdint.h>
#include <stddef.h>

// ============================================================================
// fab_store - one record model shared by every device (tablet / portable /
// dongle / phone). Records are JSON-lines in /fab/<collection>.jsonl, so the
// SAME file written on one device reads back on any other. The raw I/O is a
// pluggable backend (SD on the embedded devices, app storage on the phone), so
// feature code never knows which platform it is on - it just calls fab_append.
//
// Every record carries: t (device clock), dev (which device wrote it) and v
// (schema version), followed by the caller's fields.
// ============================================================================

#define FAB_SCHEMA_VER 1

typedef bool     (*fab_append_fn)(const char* path, const char* line);
typedef int      (*fab_read_fn)(const char* path, char* buf, int cap);
typedef bool     (*fab_exists_fn)(const char* path);
typedef uint32_t (*fab_clock_fn)();   // epoch seconds if an RTC is set, else ms

// Register the platform storage backend and this device's tag
// ("dongle","tablet","portable","phone"). Call once at startup.
void        fab_store_set_backend(fab_append_fn a, fab_read_fn r, fab_exists_fn e, const char* devtag);
void        fab_store_set_clock(fab_clock_fn f);
bool        fab_store_ready();
const char* fab_store_dev();

// Append a record to a collection (-> /fab/<coll>.jsonl). `fields` is a JSON
// body WITHOUT the braces, e.g.  "\"id\":32,\"psi\":35.0"  . fab_store wraps it
// with t/dev/v. Returns false if no backend is registered or the write failed.
bool fab_append(const char* coll, const char* fields);

// Structured event into the shared "events" collection.
bool fab_log(const char* level, const char* tag, const char* msg);

// Read a whole collection into buf (NUL-terminated). Returns bytes read, or -1.
int  fab_read(const char* coll, char* buf, int cap);

// Build just the record line (for callers that want to inspect/route it).
// Returns the length written (may exceed cap-1 like snprintf).
int  fab_store_format(char* out, int cap, const char* fields);
