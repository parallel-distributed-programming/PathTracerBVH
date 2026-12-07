// gpu_bvh_intersection.cu : compare batch GPU intersections against CPU BVH
// nvcc -std=c++17 -O3 --fmad=false -Isrc/include tests/gpu_bvh_intersection.cu src/gpu_bvh.cu src/bvh.cc src/geometry.cc src/scene.cc src/material.cc -o /tmp/gpu_bvh_intersection
#include "gpu_bvh.cuh"
#include "scene.h"
#include <cassert>
#include <cstdio>

static void check(double a, double b) {
  assert(a == b || ::fabs(a - b) <= 1e-10 * (1.0 + ::fabs(a)));
}

static void check(const Vec3& a, const Vec3& b) {
  for (int i = 0; i < 3; i++) check(a[i], b[i]);
}

// A ray through a triangle edge may hit either neighbouring triangle, or miss a
// mesh boundary edge, when host and device round differently: aarch64 host
// compilers contract a*b+c into FMA while the device uses --fmad=false. Both
// answers are correct, so such edge cases are counted instead of rejected.
static bool on_edge(const Hit& h) {
  const double e = 1e-9;
  return h.u <= e || h.v <= e || h.u + h.v >= 1.0 - e;
}

static size_t edge_ties = 0;

static void compare(const BVH& bvh, const std::vector<Triangle>& triangles,
                    const GpuBVH& gpu, const std::vector<Ray>& rays) {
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
    if (found != (device.t < kInf)) {
      // A ray grazing the boundary edge of a mesh may hit it on one side only.
      assert(on_edge(found ? cpu : device));
      edge_ties++;
      continue;
    }
    if (found && cpu.tri_id != device.tri_id) {
      // Accept only a tie on a shared edge: same distance and point, both at an edge.
      assert(on_edge(cpu) && on_edge(device));
      check(cpu.t, device.t);
      check(cpu.p, device.p);
      assert(cpu.is_triangle && device.is_triangle);
      edge_ties++;
      continue;
    }
    assert(cpu.material == device.material);
    check(cpu.t, device.t);
    check(cpu.p, device.p);
    check(cpu.n, device.n);
    check(cpu.gn, device.gn);
    check(cpu.u, device.u);
    check(cpu.v, device.v);
    assert(cpu.tri_id == device.tri_id);
    assert(cpu.is_triangle == device.is_triangle);
  }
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

  Scene scene = build_scene(1, 3);
  assert(gpu.upload(scene.bvh, scene.triangles));
  std::vector<Ray> rays;
  for (int y = 0; y < 33; y++)
    for (int x = 0; x < 65; x++)
      rays.push_back(scene.camera.generate_ray(x, y, 65, 33, 0.5, 0.5));
  // Includes a partial final block and exact block boundaries.
  for (size_t n : {size_t(0), size_t(1), size_t(255), size_t(256), size_t(257), rays.size()}) {
    std::vector<Ray> batch(rays.begin(), rays.begin() + n);
    compare(scene.bvh, scene.triangles, gpu, batch);
  }
  // Repeated calls must not retain hit state from the preceding batch.
  compare(scene.bvh, scene.triangles, gpu, basic);
  printf("GPU BVH intersection checks passed (%zu scene rays, batch boundaries and edge cases; "
         "%zu edge ties)\n", rays.size(), edge_ties);
}
