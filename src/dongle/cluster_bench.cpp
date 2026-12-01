#include "cluster_bench.h"

ClusterTarget cluster_target(BenchProfile p) {
  // C2 IPC odometer lives in DID 0x404C; CGEA IPC master value in DID 0x1E00
  // (both returned as a 3-byte km value). Request id 0x720 / response 0x728.
  if (p == BENCH_CGEA) return ClusterTarget{0x720, 0x1E00, 3};
  return ClusterTarget{0x720, 0x404C, 3};
}
