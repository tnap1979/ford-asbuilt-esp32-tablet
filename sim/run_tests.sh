#!/bin/bash
# Builds and runs the host unit tests. Extra arguments: real FORScan .abt files to round-trip.
set -e
cd "$(dirname "$0")/.."
mkdir -p .build
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/fab_core/src -Ilib/fab_sim/src \
  lib/fab_core/src/*.cpp sim/host_platform.cpp lib/fab_sim/src/fake_ecu.cpp sim/tests/test_core.cpp -o .build/test_core
.build/test_core data/db "$@"
