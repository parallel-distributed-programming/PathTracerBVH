// Isolate complete BVH construction from procedural geometry and rendering.
// Define BVH_BASELINE to compile the same harness against the original API.
#include "scene.h"

#include <chrono>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#ifdef _OPENMP
#include <omp.h>
#endif

static int integer(const char* value) {
  size_t used = 0;
  int result = std::stoi(value, &used);
  if (value[used] != '\0') throw std::invalid_argument("invalid integer");
  return result;
}

int main(int argc, char** argv) {
  try {
    int detail = 5, repeats = 5, warmups = 1, threads = 1, cutoff = 2048;
    std::string mode = "serial";
    for (int i = 1; i < argc; i += 2) {
      if (i + 1 >= argc) throw std::invalid_argument("options require values");
      std::string option = argv[i];
      const char* value = argv[i + 1];
      if (option == "--detail") detail = integer(value);
      else if (option == "--repeats") repeats = integer(value);
      else if (option == "--warmups") warmups = integer(value);
      else if (option == "--threads") threads = integer(value);
      else if (option == "--cutoff") cutoff = integer(value);
      else if (option == "--mode") mode = value;
      else throw std::invalid_argument("unknown option: " + option);
    }
    if (detail < 0 || detail > 8 || repeats < 1 || warmups < 0 || threads < 1 || cutoff < 1 ||
        (mode != "serial" && mode != "omp"))
      throw std::invalid_argument("invalid benchmark configuration");
#ifdef BVH_BASELINE
    if (mode != "serial") throw std::invalid_argument("baseline supports only serial mode");
    const char* variant = "original_serial";
#else
    const char* variant = mode == "omp" ? "omp" : "new_serial";
    BVHBuildOptions options;
    options.parallel = mode == "omp";
    options.task_cutoff = cutoff;
#endif
#ifndef _OPENMP
    if (mode == "omp") throw std::invalid_argument("OpenMP is not enabled in this executable");
#else
    omp_set_dynamic(0);
    omp_set_num_threads(threads);
#endif

    Scene scene = build_scene(1, detail);
    scene.bvh = BVH{};
    const auto& triangles = scene.triangles;
    int actual_threads = 1;
#ifdef _OPENMP
    if (mode == "omp" && triangles.size() > static_cast<size_t>(cutoff)) {
      // Match the builder's root cutoff. Above it, probe the runtime team
      // outside timing; small builds use the serial path and report one.
      #pragma omp parallel
      {
        #pragma omp single
        actual_threads = omp_get_num_threads();
      }
    }
#endif
    std::puts("variant,detail,triangles,threads,actual_threads,cutoff,repetition,build_seconds,nodes,depth");
    using Clock = std::chrono::steady_clock;
    for (int run = 0; run < warmups + repeats; ++run) {
      BVH bvh;
      const auto start = Clock::now();
#ifdef BVH_BASELINE
      bvh.build(triangles, 4);
#else
      bvh.build(triangles, 4, options);
#endif
      const auto end = Clock::now();
      if (run >= warmups) {
        double seconds = std::chrono::duration<double>(end - start).count();
        std::printf("%s,%d,%zu,%d,%d,%d,%d,%.9f,%zu,%d\n", variant, detail,
                    triangles.size(), mode == "omp" ? threads : 1, actual_threads,
                    cutoff, run - warmups + 1, seconds, bvh.nodes.size(), bvh.depth());
      }
      // Destruction, statistics and CSV output are outside the measured call.
    }
  } catch (const std::exception& error) {
    std::fprintf(stderr, "bvh_bench: %s\n", error.what());
    return 1;
  }
}
