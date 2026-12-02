// Regression tests for serial/OpenMP construction and existing BVH traversal.
// The brute-force oracle shares the repository triangle intersection routine;
// it tests BVH behavior, not that primitive routine's mathematical derivation.
#include "scene.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

static void require(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

static bool close(double a, double b) {
  return std::fabs(a - b) <= 1e-10 * std::max({1.0, std::fabs(a), std::fabs(b)});
}

static bool close(const Vec3& a, const Vec3& b) {
  return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
}

static bool same_bits(double a, double b) {
  uint64_t x, y;
  static_assert(sizeof x == sizeof a, "test requires 64-bit double");
  std::memcpy(&x, &a, sizeof x);
  std::memcpy(&y, &b, sizeof y);
  return x == y;
}

static bool same_bits(const Vec3& a, const Vec3& b) {
  return same_bits(a.x, b.x) && same_bits(a.y, b.y) && same_bits(a.z, b.z);
}

static void compare_trees(const BVH& expected, const BVH& actual) {
  require(expected.tri_index == actual.tri_index, "triangle order differs");
  require(expected.nodes.size() == actual.nodes.size(), "node count differs");
  for (size_t i = 0; i < expected.nodes.size(); ++i) {
    const BVHNode& a = expected.nodes[i];
    const BVHNode& b = actual.nodes[i];
    require(same_bits(a.box.lo, b.box.lo) && same_bits(a.box.hi, b.box.hi), "node bounds differ");
    require(a.left == b.left && a.right == b.right && a.first == b.first && a.count == b.count,
            "node topology or leaf range differs");
  }
}

static bool contains(const AABB& outer, const AABB& inner) {
  for (int axis = 0; axis < 3; ++axis) {
    if (outer.lo[axis] > inner.lo[axis] && !close(outer.lo[axis], inner.lo[axis])) return false;
    if (outer.hi[axis] < inner.hi[axis] && !close(outer.hi[axis], inner.hi[axis])) return false;
  }
  return true;
}

static void check_structure(const BVH& bvh, const std::vector<Triangle>& tris, int leaf_size) {
  require(bvh.tri_index.size() == tris.size(), "triangle index array size");
  if (tris.empty()) {
    require(bvh.nodes.empty() && bvh.depth() == 0, "empty input must clear the tree");
    return;
  }
  require(!bvh.nodes.empty(), "missing root");
  std::vector<int> primitives(tris.size()), slots(tris.size()), seen(bvh.nodes.size());
  for (int index : bvh.tri_index) {
    require(index >= 0 && static_cast<size_t>(index) < tris.size(), "invalid triangle index");
    ++primitives[index];
  }
  for (int count : primitives) require(count == 1, "triangle missing or duplicated");
  std::function<int(int)> visit = [&](int id) -> int {
    require(id >= 0 && static_cast<size_t>(id) < bvh.nodes.size(), "invalid node index");
    require(seen[id]++ == 0, "cycle or multiple parents");
    const BVHNode& node = bvh.nodes[id];
    for (int axis = 0; axis < 3; ++axis) {
      require(std::isfinite(node.box.lo[axis]) && std::isfinite(node.box.hi[axis]), "nonfinite bound");
      require(node.box.lo[axis] <= node.box.hi[axis], "inverted bounds");
    }
    if (node.left < 0) {
      require(node.left == -1 && node.right == -1, "invalid leaf markers");
      require(node.count > 0 && node.count <= leaf_size, "invalid leaf occupancy");
      require(node.first >= 0 && static_cast<size_t>(node.first) + node.count <= tris.size(), "invalid leaf range");
      for (int i = node.first; i < node.first + node.count; ++i) {
        ++slots[i];
        require(contains(node.box, bounds(tris[bvh.tri_index[i]])), "leaf does not enclose triangle");
      }
      return 1;
    }
    require(node.right >= 0, "missing right child");
    int left = visit(node.left), right = visit(node.right);
    require(contains(node.box, bvh.nodes[node.left].box), "parent does not enclose left child");
    require(contains(node.box, bvh.nodes[node.right].box), "parent does not enclose right child");
    return 1 + std::max(left, right);
  };
  require(visit(0) == bvh.depth(), "incorrect depth statistic");
  for (int count : seen) require(count == 1, "unreachable node");
  for (int count : slots) require(count == 1, "overlapping or missing leaf range");
}

static double random_unit(uint64_t& state) {
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return static_cast<double>(state >> 11) * (1.0 / 9007199254740992.0);
}

struct Probe {
  Ray ray;
  bool hit = false;
  Hit nearest;
  std::vector<Hit> ties;
};

static std::vector<Probe> make_probes(const std::vector<Triangle>& tris, const Camera* camera) {
  std::vector<Ray> rays = {{Vec3(0, 0, 4), Vec3(0, 0, -1)},
                           {Vec3(100, 100, 100), normalize(Vec3(1, 0.7, 0.3))}};
  uint64_t state = 0x4b56485f74657374ULL;
  for (int i = 0; i < 128; ++i) {
    Vec3 origin(6 * random_unit(state) - 3, 4 * random_unit(state) - 1, 8 * random_unit(state) - 3);
    Vec3 target(2 * random_unit(state) - 1, 2 * random_unit(state), 2 * random_unit(state) - 1);
    require(length(target - origin) > 1e-12, "zero random direction");
    rays.push_back({origin, normalize(target - origin)});
  }
  if (camera) {
    for (int y = 0; y < 8; ++y)
      for (int x = 0; x < 8; ++x)
        rays.push_back(camera->generate_ray(x, y, 8, 8, 0.37, 0.61));
  }
  std::vector<Probe> probes;
  for (const Ray& ray : rays) {
    Probe probe;
    probe.ray = ray;
    std::vector<Hit> hits;
    for (const Triangle& tri : tris) {
      Hit candidate;
      if (::intersect(ray, tri, candidate)) {
        hits.push_back(candidate);
        if (candidate.t < probe.nearest.t) probe.nearest = candidate;
        probe.hit = true;
      }
    }
    for (const Hit& candidate : hits)
      if (close(candidate.t, probe.nearest.t)) probe.ties.push_back(candidate);
    probes.push_back(std::move(probe));
  }
  return probes;
}

struct Statistics {
  uint64_t serial_builds = 0, parallel_builds = 0, ray_checks = 0;
  uint64_t hits = 0, misses = 0, ties = 0, rejected_options = 0;
};

static void check_rays(const BVH& bvh, const std::vector<Triangle>& tris,
                       const std::vector<Probe>& probes, Statistics& stats) {
  for (const Probe& probe : probes) {
    Hit actual;
    bool found = bvh.intersect(probe.ray, tris, actual);
    ++stats.ray_checks;
    require(found == probe.hit, "hit/miss differs from brute force");
    if (!found) {
      ++stats.misses;
      continue;
    }
    ++stats.hits;
    require(close(actual.t, probe.nearest.t) && close(actual.p, probe.nearest.p), "nearest hit differs");
    bool identity = false;
    for (const Hit& candidate : probe.ties)
      identity |= actual.material == candidate.material && close(actual.n, candidate.n);
    require(identity, "material/normal not from a nearest candidate");
    if (probe.ties.size() > 1) ++stats.ties;
  }
}

static Triangle triangle(double size, double x, double z, int material) {
  return {Vec3(x - size, -size, z), Vec3(x + size, -size, z), Vec3(x, 2 * size, z), material};
}

static void expect_invalid(BVH& bvh, const std::vector<Triangle>& tris, int leaf_size,
                           const BVHBuildOptions& options, Statistics& stats) {
  const BVH before = bvh;
  bool rejected = false;
  try {
    bvh.build(tris, leaf_size, options);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "invalid build options were accepted");
  compare_trees(before, bvh);
  ++stats.rejected_options;
}

int main() {
  try {
    struct Case { std::string name; std::vector<Triangle> tris; };
    std::vector<Case> cases = {{"empty", {}}, {"single", {triangle(1, 0, 0, 0)}}};
    for (int count : {4, 5, 17}) {
      Case c{"leaf_boundary_" + std::to_string(count), {}};
      for (int i = 0; i < count; ++i) c.tris.push_back(triangle(0.4, (i - 2) * 0.7, i * 0.1, i));
      cases.push_back(std::move(c));
    }
    Case same{"same_centroid_9", {}};
    for (int i = 0; i < 9; ++i) same.tris.push_back(triangle(0.2 + i * 0.15, 0, 0, i));
    cases.push_back(std::move(same));
    cases.push_back({"degenerate", {{Vec3(-1, 0, 0), Vec3(0, 0, 0), Vec3(1, 0, 0), 0}}});
    Case random{"random_257", {}};
    uint64_t state = 0xb76f823493ULL;
    for (int i = 0; i < 257; ++i) {
      Vec3 center(4 * random_unit(state) - 2, 2 * random_unit(state), 4 * random_unit(state) - 2);
      Vec3 a(random_unit(state), random_unit(state), random_unit(state));
      Vec3 b(random_unit(state), random_unit(state), random_unit(state));
      random.tris.push_back({center - a, center + a, center + b, i});
    }
    cases.push_back(std::move(random));
    Scene scene = build_scene(1, 3);
    cases.push_back({"scene1_D3", scene.triangles});
    Statistics stats;
#ifdef _OPENMP
    omp_set_dynamic(0);
#endif
    for (const Case& c : cases) {
      auto probes = make_probes(c.tris, c.name == "scene1_D3" ? &scene.camera : nullptr);
      for (int leaf_size : {1, 3, 4, 7, 8}) {
        BVH serial;
        serial.build(c.tris, leaf_size);
        ++stats.serial_builds;
        check_structure(serial, c.tris, leaf_size);
        check_rays(serial, c.tris, probes, stats);
        BVH rebuilt = serial;
        rebuilt.build({}, leaf_size);
        check_structure(rebuilt, {}, leaf_size);
        rebuilt.build(c.tris, leaf_size);
        compare_trees(serial, rebuilt);
#ifdef _OPENMP
        for (int threads : {1, 2, 4, 8}) {
          omp_set_num_threads(threads);
          for (int cutoff : {1, 32, 2048, 1000000}) {
            BVH parallel;
            BVHBuildOptions options{true, cutoff};
            for (int repeat = 0; repeat < 2; ++repeat) {
              parallel.build(c.tris, leaf_size, options);
              ++stats.parallel_builds;
              compare_trees(serial, parallel);
              check_structure(parallel, c.tris, leaf_size);
              check_rays(parallel, c.tris, probes, stats);
              parallel.build({}, leaf_size, options);
              check_structure(parallel, {}, leaf_size);
            }
          }
        }
#endif
      }
      std::printf("PASS %s\n", c.name.c_str());
    }
    BVH existing;
    existing.build(cases[1].tris, 4);
    for (int leaf : {0, -1}) {
      expect_invalid(existing, cases[1].tris, leaf, {}, stats);
      expect_invalid(existing, {}, leaf, {}, stats);
    }
    for (int cutoff : {0, -1}) {
      expect_invalid(existing, cases[1].tris, 4, {false, cutoff}, stats);
      expect_invalid(existing, {}, 4, {false, cutoff}, stats);
    }
#ifndef _OPENMP
    expect_invalid(existing, cases[1].tris, 4, {true, 1}, stats);
    expect_invalid(existing, {}, 4, {true, 1}, stats);
#endif
    require(stats.hits > 0 && stats.misses > 0 && stats.ties > 0, "missing ray coverage category");
    std::printf("PASS serial_cases=%llu parallel_cases=%llu ray_checks=%llu hits=%llu misses=%llu ties=%llu rejected_options=%llu\n",
        static_cast<unsigned long long>(stats.serial_builds), static_cast<unsigned long long>(stats.parallel_builds),
        static_cast<unsigned long long>(stats.ray_checks), static_cast<unsigned long long>(stats.hits),
        static_cast<unsigned long long>(stats.misses), static_cast<unsigned long long>(stats.ties),
        static_cast<unsigned long long>(stats.rejected_options));
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
