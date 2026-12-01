#!/bin/bash
set -e
cd "$(dirname "$0")/.."
mkdir -p .build
g++ -std=c++17 -O1 -g -Wall -fsanitize=address,undefined \
  -Ilib/fab_core/src -Ilib/fab_cluster/src -Ilib/fab_sim/src \
  lib/fab_core/src/*.cpp lib/fab_cluster/src/cluster_driver.cpp lib/fab_cluster/src/sim_ingest.cpp \
  lib/fab_sim/src/fake_ecu.cpp sim/host_platform.cpp sim/tests/test_cluster.cpp -o .build/test_cluster
.build/test_cluster
