// gpu_bvh_intersection.cu : compare batch GPU intersections against CPU BVH
// nvcc -std=c++17 -O3 --fmad=false -Isrc/include tests/gpu_bvh_intersection.cu src/gpu_bvh.cu src/bvh.cc src/geometry.cc src/scene.cc src/material.cc -o /tmp/gpu_bvh_intersection
#include "gpu_bvh.cuh"
#include "scene.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

static bool close(double a, double b) {
  return a == b || (std::isfinite(a) && std::isfinite(b) &&
                    std::fabs(a - b) <= 1e-10 * (1.0 + std::fabs(a)));
}

static bool close(const Vec3& a, const Vec3& b) {
  return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
}

static bool same_vertex(const Vec3& a, const Vec3& b) {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

// Bound ambiguity tightly in barycentric space, where edge weights are zero.
constexpr long double kEdgeTolerance = 64 * std::numeric_limits<double>::epsilon();

static bool on_shared_boundary(const Triangle& tri, const Triangle& other,
                               long double u, long double v, int min_shared_vertices) {
  const Vec3 vertices[] = {tri.v0, tri.v1, tri.v2};
  const long double weights[] = {1.0L - u - v, u, v};
  int shared = 0;
  for (int i = 0; i < 3; i++) {
    const Vec3& v = vertices[i];
    if (same_vertex(v, other.v0) || same_vertex(v, other.v1) || same_vertex(v, other.v2)) {
      shared++;
    } else if (std::fabs(weights[i]) > kEdgeTolerance) {
      return false;
    }
  }
  return shared >= min_shared_vertices && shared <= 2;
}

static bool valid_triangle_hit(const Ray& ray, const std::vector<Triangle>& triangles,
                               const Hit& hit) {
  if (hit.tri_id < 0 || static_cast<size_t>(hit.tri_id) >= triangles.size() ||
      !hit.is_triangle || !(hit.t > kEps && std::isfinite(hit.t)) ||
      !(hit.u >= 0.0 && hit.v >= 0.0 && hit.u + hit.v <= 1.0)) {
    return false;
  }
  const Triangle& tri = triangles[hit.tri_id];
  const Vec3 e1 = tri.v1 - tri.v0;
  const Vec3 e2 = tri.v2 - tri.v0;
  const Vec3 normal = normalize(cross(e1, e2));
  return hit.material == tri.material && close(hit.p, ray.o + ray.d * hit.t) &&
         close(hit.p, tri.v0 + e1 * hit.u + e2 * hit.v) &&
         close(hit.gn, normal) && close(hit.n, normal);
}

static bool agree(const Ray& ray, const std::vector<Triangle>& triangles,
                  bool cpu_found, const Hit& cpu, const Hit& device) {
  if (!close(cpu.t, device.t) || !close(cpu.p, device.p) ||
      cpu_found != (device.t < kInf)) {
    return false;
  }
  if (cpu_found && (!valid_triangle_hit(ray, triangles, cpu) ||
                    !valid_triangle_hit(ray, triangles, device))) {
    return false;
  }
  if (cpu.tri_id == device.tri_id) {
    return cpu.material == device.material && cpu.is_triangle == device.is_triangle &&
           close(cpu.n, device.n) && close(cpu.gn, device.gn) &&
           close(cpu.u, device.u) && close(cpu.v, device.v);
  }
  if (!cpu_found) return false;

  // The same edge or vertex can belong to faces with different hit data.
  const Triangle& cpu_tri = triangles[cpu.tri_id];
  const Triangle& device_tri = triangles[device.tri_id];
  return on_shared_boundary(cpu_tri, device_tri, cpu.u, cpu.v, 1) &&
         on_shared_boundary(device_tri, cpu_tri, device.u, device.v, 1);
}

struct ReferenceHit {
  long double t, u, v;
};

// Recompute only disputed scene rays with wider arithmetic and no BVH pruning.
// Allow a small rounding margin on either side of each triangle edge.
static bool reference_intersect(const Ray& ray, const Triangle& tri, ReferenceHit& hit) {
  using WideVec = std::array<long double, 3>;
  const auto subtract = [](const Vec3& a, const Vec3& b) -> WideVec {
    return {static_cast<long double>(a.x) - b.x,
            static_cast<long double>(a.y) - b.y,
            static_cast<long double>(a.z) - b.z};
  };
  const auto cross_wide = [](const WideVec& a, const WideVec& b) -> WideVec {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]};
  };
  const auto dot_wide = [](const WideVec& a, const WideVec& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  };
  const WideVec direction{ray.d.x, ray.d.y, ray.d.z};
  const WideVec e1 = subtract(tri.v1, tri.v0);
  const WideVec e2 = subtract(tri.v2, tri.v0);
  const WideVec p = cross_wide(direction, e2);
  const long double det = dot_wide(e1, p);
  if (std::fabs(det) < 1e-12L) return false;
  const WideVec origin = subtract(ray.o, tri.v0);
  const WideVec q = cross_wide(origin, e1);
  hit = {dot_wide(e2, q) / det, dot_wide(origin, p) / det, dot_wide(direction, q) / det};
  return hit.t > kEps && hit.u >= -kEdgeTolerance && hit.v >= -kEdgeTolerance &&
         1.0L - hit.u - hit.v >= -kEdgeTolerance;
}

static bool shared_edge_hit_miss(const Ray& ray, const std::vector<Triangle>& triangles,
                                 const Hit& hit, const Hit& miss) {
  if (!valid_triangle_hit(ray, triangles, hit) ||
      !agree(ray, triangles, false, Hit{}, miss)) {
    return false;
  }
  const Triangle& tri = triangles[hit.tri_id];
  ReferenceHit reported;
  if (!reference_intersect(ray, tri, reported)) return false;
  const long double t_tol = kEdgeTolerance * (1.0L + std::fabs(reported.t));
  if (std::fabs(reported.t - hit.t) > t_tol) return false;

  bool adjacent = false;
  for (const Triangle& other : triangles) {
    if (&other == &tri) continue;
    ReferenceHit candidate;
    if (!reference_intersect(ray, other, candidate) || candidate.t > reported.t + t_tol) {
      continue;
    }
    const bool interior = candidate.u > kEdgeTolerance && candidate.v > kEdgeTolerance &&
                          1.0L - candidate.u - candidate.v > kEdgeTolerance;
    if (candidate.t < reported.t - t_tol || interior) return false;
    if (on_shared_boundary(tri, other, reported.u, reported.v, 2) &&
        on_shared_boundary(other, tri, candidate.u, candidate.v, 2)) {
      adjacent = true;
    }
  }
  return adjacent;
}

// Passing a counter enables edge diagnostics for the scene comparison.
static std::vector<Hit> compare(const BVH& bvh, const std::vector<Triangle>& triangles,
                               const GpuBVH& gpu, const std::vector<Ray>& rays,
                               size_t* edge_misses = nullptr) {
  if (edge_misses) *edge_misses = 0;
  // Old outputs must be replaced, including when the new result is a miss.
  std::vector<Hit> hits(3);
  hits[0].t = 0;
  hits[0].material = 99;
  assert(intersect_rays_gpu(gpu, rays, hits));
  assert(hits.size() == rays.size());
  for (size_t i = 0; i < rays.size(); i++) {
    Hit cpu;
    bool found = bvh.intersect(rays[i], triangles, cpu);
    const Hit& device = hits[i];
    if (agree(rays[i], triangles, found, cpu, device)) continue;
    const bool device_found = device.t < kInf;
    const bool edge_miss = edge_misses && found != device_found &&
                           shared_edge_hit_miss(rays[i], triangles,
                                                found ? cpu : device, found ? device : cpu);
    std::fprintf(stderr,
                 "%s at ray %zu of %zu: CPU tri_id=%d material=%d t=%.17g; "
                 "GPU tri_id=%d material=%d t=%.17g\n",
                 edge_miss ? "Shared-edge hit/miss" : "Intersection mismatch",
                 i, rays.size(), cpu.tri_id, cpu.material, cpu.t,
                 device.tri_id, device.material, device.t);
    if (!edge_miss) std::abort();
    ++*edge_misses;
  }
  return hits;
}

static void check_shared_edge(GpuBVH& gpu) {
  const Vec3 a(0, -1, 2), b(0, 1, 2);
  const std::vector<Triangle> triangles = {
    {a, b, Vec3(-1, 0, 2), 7},
    {b, a, Vec3(1, 0, 3), 8},
  };
  const Vec3 forward(0, 0, 1);
  const Ray edge{Vec3(0, 0.25, 0), forward};
  const Ray left{Vec3(-0.25, 0.25, 0), forward};
  const Ray right{Vec3(0.25, 0.25, 0), forward};
  const Ray miss{Vec3(2, 0.25, 0), forward};

  // Exercise the tie comparison even on devices that choose the same triangle.
  Hit first, second;
  assert(::intersect(edge, triangles[0], first));
  assert(::intersect(edge, triangles[1], second));
  first.tri_id = 0;
  second.tri_id = 1;
  assert(agree(edge, triangles, true, first, second));
  assert(!agree(edge, triangles, true, first, Hit{}));
  Hit wrong_material = second;
  wrong_material.material = first.material;
  assert(!agree(edge, triangles, true, first, wrong_material));
  Hit wrong_distance = second;
  wrong_distance.t += 0.25;
  assert(!agree(edge, triangles, true, first, wrong_distance));
  assert(shared_edge_hit_miss(edge, triangles, first, Hit{}));
  assert(shared_edge_hit_miss(edge, triangles, second, Hit{}));
  assert(!shared_edge_hit_miss(edge, triangles, wrong_material, Hit{}));
  assert(!shared_edge_hit_miss(edge, triangles, wrong_distance, Hit{}));
  Hit inside;
  assert(::intersect(left, triangles[0], inside));
  inside.tri_id = 0;
  assert(!shared_edge_hit_miss(left, triangles, inside, Hit{}));
  auto occluded = triangles;
  occluded.push_back({Vec3(-1, -1, 1), Vec3(1, -1, 1), Vec3(0, 1, 1), 9});
  assert(!shared_edge_hit_miss(edge, occluded, first, Hit{}));

  auto vertex_triangles = triangles;
  vertex_triangles.push_back({a, Vec3(1, -2, 2), Vec3(-1, -2, 2), 9});
  const Ray vertex{Vec3(0, -1, 0), forward};
  Hit vertex_first, vertex_third;
  assert(::intersect(vertex, vertex_triangles[0], vertex_first));
  assert(::intersect(vertex, vertex_triangles[2], vertex_third));
  vertex_first.tri_id = 0;
  vertex_third.tri_id = 2;
  assert(agree(vertex, vertex_triangles, true, vertex_first, vertex_third));
  assert(!shared_edge_hit_miss(vertex, vertex_triangles, vertex_third, Hit{}));

  BVH bvh;
  bvh.build(triangles, 1);
  assert(gpu.upload(bvh, triangles));
  const auto hits = compare(bvh, triangles, gpu, {edge, left, right, miss});
  assert((hits[0].tri_id == 0 || hits[0].tri_id == 1) && close(hits[0].t, 2.0));
  assert(hits[1].tri_id == 0 && close(hits[1].t, 2.0));
  assert(hits[2].tri_id == 1 && close(hits[2].t, 2.25));
  assert(hits[3].tri_id == -1 && hits[3].t == kInf);
}

int main() {
  BVH empty;
  GpuBVH gpu;
  std::vector<Ray> basic = {
    {Vec3(0, 0, 0), Vec3(0, 0, 1)},
    {Vec3(0, 0, 5), Vec3(0, 0, -1)},
    {Vec3(0, 0, 0), Vec3(0, 0, -1)},
    {Vec3(3, 3, 0), Vec3(0, 0, 1)},
    {Vec3(0, 0, 1), Vec3(1, 0, 0)},
    {Vec3(-1, -1, 0), Vec3(0, 0, 1)}
  };
  compare(empty, {}, gpu, {});
  compare(empty, {}, gpu, basic);

  // One leaf encounters the far triangle first: all triangles must be tested.
  std::vector<Triangle> triangles = {
    {Vec3(-1, -1, 4), Vec3(1, -1, 4), Vec3(0, 1, 4), 4},
    {Vec3(-1, -1, 2), Vec3(1, -1, 2), Vec3(0, 1, 2), 2}
  };
  BVH bvh;
  bvh.build(triangles, 4);
  assert(gpu.upload(bvh, triangles));
  compare(bvh, triangles, gpu, basic);
  std::vector<Hit> hits;
  assert(intersect_rays_gpu(gpu, {basic[0]}, hits));
  assert(hits[0].t == 2 && hits[0].material == 2);
  bvh.build(triangles, 1);
  assert(gpu.upload(bvh, triangles));
  compare(bvh, triangles, gpu, basic);
  assert(gpu.upload(empty, {}));
  compare(empty, {}, gpu, basic);

  check_shared_edge(gpu);

  Scene scene = build_scene(1, 3);
  assert(gpu.upload(scene.bvh, scene.triangles));
  std::vector<Ray> rays;
  for (int y = 0; y < 33; y++)
    for (int x = 0; x < 65; x++)
      rays.push_back(scene.camera.generate_ray(x, y, 65, 33, 0.5, 0.5));
  // Includes a partial final block and exact block boundaries.
  size_t scene_edge_misses = 0;
  for (size_t n : {size_t(0), size_t(1), size_t(255), size_t(256), size_t(257), rays.size()}) {
    std::vector<Ray> batch(rays.begin(), rays.begin() + n);
    compare(scene.bvh, scene.triangles, gpu, batch, &scene_edge_misses);
  }
  // Repeated calls must not retain hit state from the preceding batch.
  compare(scene.bvh, scene.triangles, gpu, basic);
  printf("GPU BVH intersection checks passed (%zu scene rays, %zu shared-edge hit/miss diagnostics)\n",
         rays.size(), scene_edge_misses);
}
