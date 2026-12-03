#!/bin/bash
# Host simulator for the T-Embed pocket UI (320x170).  LVGL_DIR=/path/to/lvgl sim/run_sim_embed.sh <outdir>
set -e
cd "$(dirname "$0")/.."
LVGL_DIR=${LVGL_DIR:-../lvgl}
B=.build/sim; mkdir -p $B/lv
CF="-O1 -g -DLV_CONF_INCLUDE_SIMPLE -Iinclude -I$LVGL_DIR -Ilib/fab_core/src -Ilib/fab_sim/src -Isim"
if [ ! -f $B/liblvgl.a ] || [ include/lv_conf.h -nt $B/liblvgl.a ]; then
  echo "building LVGL..."
  find $LVGL_DIR/src -name '*.c' | xargs -P 4 -I{} sh -c 'gcc -c '"$CF"' -w "$1" -o '"$B"'/lv/$(echo "$1" | md5sum | cut -c1-12).o' _ {}
  rm -f $B/liblvgl.a; ar rcs $B/liblvgl.a $B/lv/*.o
fi
g++ -std=c++17 $CF -DSIM_EMBED -Isim/embed_shim -Wall -Wextra -fsanitize=address,undefined lib/fab_core/src/*.cpp src/app/*.cpp \
  src/embed_ui/ui_embed.cpp sim/embed_stubs.cpp sim/host_platform.cpp lib/fab_sim/src/fake_ecu.cpp sim/sim_main.cpp $B/liblvgl.a -o $B/sim_embed
OUT=${1:-.build/shots_embed}; mkdir -p "$OUT"; shift || true
$B/sim_embed "$OUT" "$@"
