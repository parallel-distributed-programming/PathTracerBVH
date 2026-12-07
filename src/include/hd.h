// hd.h : marks functions that CPU code and CUDA kernels share
#pragma once

#ifdef __CUDACC__
#define HD __host__ __device__
#else
#define HD
#endif

#include <cmath>

// Device-safe equivalents of std::clamp, std::max, std::min and std::isfinite,
// with the same comparison order so CPU results do not change.
HD inline double hd_clamp(double v, double lo, double hi) { return v < lo ? lo : (hi < v ? hi : v); }
HD inline double hd_max(double a, double b) { return a < b ? b : a; }
HD inline double hd_min(double a, double b) { return b < a ? b : a; }
HD inline bool hd_isfinite(double x) {
#ifdef __CUDA_ARCH__
  return isfinite(x);
#else
  return std::isfinite(x);
#endif
}
