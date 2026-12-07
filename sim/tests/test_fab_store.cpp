#include "fab_store.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <map>

static std::map<std::string, std::string> g_files;   // path -> contents
static bool mock_append(const char* path, const char* line) {
    g_files[path] += line; g_files[path] += "\n"; return true;
}
static int mock_read(const char* path, char* buf, int cap) {
    auto it = g_files.find(path);
    if (it == g_files.end()) return -1;
    int n = (int)it->second.size(); if (n > cap - 1) n = cap - 1;
    memcpy(buf, it->second.data(), n); buf[n] = 0; return n;
}
static bool mock_exists(const char* path) { return g_files.count(path) > 0; }
static uint32_t mock_clock() { return 1000; }

int g_fail = 0;
#define CHECK(c) do{ if(!(c)){printf("FAIL %d: %s\n",__LINE__,#c);g_fail++;} }while(0)

int main() {
    // No backend yet -> writes fail cleanly.
    CHECK(!fab_store_ready());
    CHECK(!fab_append("sensors", "\"id\":1"));

    fab_store_set_backend(mock_append, mock_read, mock_exists, "dongle");
    fab_store_set_clock(mock_clock);
    CHECK(fab_store_ready());
    CHECK(std::string(fab_store_dev()) == "dongle");

    // Append wraps fields with t/dev/v and goes to /fab/<coll>.jsonl
    CHECK(fab_append("lin", "\"id\":32,\"data\":\"01FF\""));
    const std::string& lin = g_files["/fab/lin.jsonl"];
    CHECK(lin == "{\"t\":1000,\"dev\":\"dongle\",\"v\":1,\"id\":32,\"data\":\"01FF\"}\n");

    // fab_log -> events collection with escaping
    CHECK(fab_log("W", "LIN", "quote \" and \\ slash"));
    const std::string& ev = g_files["/fab/events.jsonl"];
    CHECK(ev.find("\"lvl\":\"W\"") != std::string::npos);
    CHECK(ev.find("\"tag\":\"LIN\"") != std::string::npos);
    CHECK(ev.find("quote \\\" and \\\\ slash") != std::string::npos);   // escaped

    // Round-trip read
    char buf[256];
    int n = fab_read("lin", buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(std::string(buf) == lin);
    CHECK(fab_read("nope", buf, sizeof(buf)) == -1);

    // format helper
    char line[128]; fab_store_format(line, sizeof(line), "\"x\":5");
    CHECK(std::string(line) == "{\"t\":1000,\"dev\":\"dongle\",\"v\":1,\"x\":5}");

    printf(g_fail ? "FAILED %d\n" : "test_fab_store: all pass\n", g_fail);
    return g_fail ? 1 : 0;
}
