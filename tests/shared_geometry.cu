// shared_geometry.cu : compare shared math and geometry on host and device
// nvcc -std=c++17 -Isrc/include tests/shared_geometry.cu -o /tmp/shared_geometry
#include "geometry.h"
#include <cuda_runtime.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Result {
  Hit triangle, sphere;
  Vec3 math, lo, hi, centroid;
  double area, component;
  bool triangle_found, sphere_found, box_found;
};

HD Result evaluate(const Ray& ray, double limit) {
  Triangle triangle{Vec3(-1, -1, 2), Vec3(1, -1, 2), Vec3(0, 1, 2), 7};
  Sphere sphere{Vec3(0, 0, 4), 1, 9};
  AABB box = bounds(triangle);
  box.expand(bounds(sphere));
  Result result;
  result.triangle.t = limit;
  result.sphere.t = limit;
  result.triangle_found = intersect(ray, triangle, result.triangle);
  result.sphere_found = intersect(ray, sphere, result.sphere);
  result.box_found = box.intersect(ray, kEps, limit);
  result.lo = box.lo;
  result.hi = box.hi;
  result.centroid = box.centroid();
  result.area = box.surface_area();
  Vec3 a(1, -2, 3), b(-4, 5, 6);
  a += b;
  a *= b;
  a *= 0.5;
  result.math = normalize(cross(a, b)) + 2.0 * vmin(a, b) - vmax(a, b) - (-b);
  result.component = max_component(a);
  return result;
}

__global__ void evaluate_kernel(const Ray* rays, const double* limits, Result* results, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) results[i] = evaluate(rays[i], limits[i]);
}

static void check_cuda(cudaError_t error) {
  if (error != cudaSuccess) {
    fprintf(stderr, "CUDA error: %s\n", cudaGetErrorString(error));
    std::abort();
  }
}

static void check(double a, double b) {
  assert(a == b || ::fabs(a - b) <= 1e-12 * (1.0 + ::fabs(a)));
}

static void check(const Vec3& a, const Vec3& b) {
  for (int i = 0; i < 3; i++) check(a[i], b[i]);
}

static void check(const Hit& a, const Hit& b) {
  check(a.t, b.t);
  check(a.p, b.p);
  check(a.n, b.n);
  check(a.gn, b.gn);
  check(a.u, b.u);
  check(a.v, b.v);
  assert(a.tri_id == b.tri_id);
  assert(a.is_triangle == b.is_triangle);
  assert(a.material == b.material);
}

int main() {
  std::vector<Ray> rays = {
    {Vec3(0, 0, 0), Vec3(0, 0, 1)},
    {Vec3(0, 0, 6), Vec3(0, 0, -1)},
    {Vec3(0, 0, 2), Vec3(1, 0, 0)},
    {Vec3(0, 0, 4), Vec3(0, 0, 1)},
    {Vec3(-1, -1, 0), Vec3(0, 0, 1)},
    {Vec3(4, 4, 0), Vec3(0, 0, 1)},
    {Vec3(0, 0, 0), Vec3(0, 0, -1)}
  };
  for (int y = -10; y <= 10; y++)
    for (int x = -10; x <= 10; x++)
      rays.push_back({Vec3(0, 0, 0), normalize(Vec3(x * 0.1, y * 0.1, 1))});
  std::vector<double> limits(rays.size(), kInf);
  // Exact hit distances and a closer pre-existing hit must reject replacement.
  for (double limit : {1.0, 2.0, 3.0, kEps}) {
    rays.push_back(rays[0]);
    limits.push_back(limit);
  }
  Result center = evaluate(rays[0], kInf);
  assert(center.triangle_found && center.triangle.material == 7 && center.triangle.t == 2);
  assert(center.sphere_found && center.sphere.material == 9 && center.sphere.t == 3);
  assert(!evaluate(rays[0], 2).triangle_found);
  assert(!evaluate(rays[2], kInf).triangle_found);
  assert(evaluate(rays[3], kInf).sphere.t == 1);
  assert(!evaluate(rays[5], kInf).box_found);

  Ray* device_rays = nullptr;
  double* device_limits = nullptr;
  Result* device_results = nullptr;
  size_t n = rays.size();
  check_cuda(cudaMalloc(&device_rays, n * sizeof(Ray)));
  check_cuda(cudaMalloc(&device_limits, n * sizeof(double)));
  check_cuda(cudaMalloc(&device_results, n * sizeof(Result)));
  check_cuda(cudaMemcpy(device_rays, rays.data(), n * sizeof(Ray), cudaMemcpyHostToDevice));
  check_cuda(cudaMemcpy(device_limits, limits.data(), n * sizeof(double), cudaMemcpyHostToDevice));
  evaluate_kernel<<<(n + 127) / 128, 128>>>(device_rays, device_limits, device_results, n);
  check_cuda(cudaGetLastError());
  check_cuda(cudaDeviceSynchronize());
  std::vector<Result> results(n);
  check_cuda(cudaMemcpy(results.data(), device_results, n * sizeof(Result), cudaMemcpyDeviceToHost));
  check_cuda(cudaFree(device_results));
  check_cuda(cudaFree(device_limits));
  check_cuda(cudaFree(device_rays));
  for (size_t i = 0; i < n; i++) {
    Result host = evaluate(rays[i], limits[i]);
    const Result& device = results[i];
    assert(host.triangle_found == device.triangle_found);
    assert(host.sphere_found == device.sphere_found);
    assert(host.box_found == device.box_found);
    check(host.triangle, device.triangle);
    check(host.sphere, device.sphere);
    check(host.math, device.math);
    check(host.lo, device.lo);
    check(host.hi, device.hi);
    check(host.centroid, device.centroid);
    check(host.area, device.area);
    check(host.component, device.component);
  }
  printf("Shared math and geometry checks passed for %zu rays\n", n);
}
