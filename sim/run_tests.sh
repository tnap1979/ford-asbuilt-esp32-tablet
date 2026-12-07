#!/bin/bash
# Builds and runs the host unit tests. Extra arguments: real FORScan .abt files to round-trip.
set -e
cd "$(dirname "$0")/.."
mkdir -p .build
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/fab_core/src -Ilib/fab_sim/src \
  lib/fab_core/src/*.cpp sim/host_platform.cpp lib/fab_sim/src/fake_ecu.cpp sim/tests/test_core.cpp -o .build/test_core
.build/test_core data/db "$@"
# Auto-Fix engine against the real factory file (skips if absent).
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/fab_core/src -Ilib/fab_store/src \
  lib/fab_core/src/*.cpp sim/host_platform.cpp src/app/autofix.cpp sim/tests/test_autofix.cpp -o .build/test_autofix
.build/test_autofix "${FACTORY_AB:-/mnt/user-data/uploads/Antigravity_Backup/.gemini/config/skills/ford-asbuilt-database/resources/3FA6P0VP8HR345192.ab}"

g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/fab_core/src -Ilib/fab_store/src \
  lib/fab_core/src/tpms_decode.cpp sim/tests/test_tpms.cpp -o .build/test_tpms
.build/test_tpms

# Plain-English as-built explanations (shared by tablet, portable and phone).
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Isrc/app -Ilib/fab_core/src -Ilib/fab_store/src \
  lib/fab_core/src/*.cpp sim/host_platform.cpp src/app/ab_explain.cpp sim/tests/test_explain.cpp -o .build/test_explain
.build/test_explain

# Generic ELM327-type adapters (ELM327, clone, OBDLink/STN) through the emulator on the demo car.
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Isrc/app -Ilib/fab_core/src -Ilib/fab_sim/src \
  lib/fab_core/src/*.cpp lib/fab_sim/src/fake_ecu.cpp lib/fab_sim/src/fake_elm.cpp sim/host_platform.cpp \
  sim/tests/test_elm.cpp -o .build/test_elm
.build/test_elm

# Car controls: learn pick logic, persistence, dongle wire format.
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Isrc/app -Ilib/fab_core/src -Ilib/fab_store/src \
  lib/fab_core/src/*.cpp sim/host_platform.cpp src/app/controls.cpp sim/tests/test_controls.cpp -o .build/test_controls
.build/test_controls

# fab_store: shared record store (schema, backend abstraction, escaping).
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/fab_core/src -Ilib/fab_store/src \
  lib/fab_store/src/fab_store.cpp sim/tests/test_fab_store.cpp -o .build/test_fab_store
.build/test_fab_store
