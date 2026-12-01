#!/bin/bash
# Builds the host simulator (needs gcc/g++ and a checkout of LVGL v8.4.0) and renders screenshots.
#   LVGL_DIR=/path/to/lvgl sim/run_sim.sh <outdir> [VIN] [.abt files...]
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
g++ -std=c++17 $CF -Wall -Wextra -fsanitize=address,undefined lib/fab_core/src/*.cpp src/app/*.cpp src/ui/*.cpp \
  sim/host_platform.cpp lib/fab_sim/src/fake_ecu.cpp sim/sim_main.cpp $B/liblvgl.a -o $B/sim
OUT=${1:-.build/shots}; mkdir -p "$OUT"; shift || true
$B/sim "$OUT" "$@"
