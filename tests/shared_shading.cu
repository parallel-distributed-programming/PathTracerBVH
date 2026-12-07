// shared_shading.cu : compare shared RNG, BSDF, camera, light-sampling and
// shading-normal code on host and device
// Build (one line): nvcc -std=c++17 -O3 --fmad=false -Isrc/include tests/shared_shading.cu
//   src/scene.cc src/bvh.cc src/material.cc src/geometry.cc -o /tmp/shared_shading
#include "material_impl.h"
#include "scene_impl.h"
#include <cuda_runtime.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct SceneArrays {
  const Material* materials;
  const Triangle* triangles;
  const TriangleNormals* tri_normals;
  const AreaLight* lights;
  const double* light_cdf;
  const Sphere* spheres;
  int num_materials, num_triangles, num_normals, num_lights, num_spheres;
  double total_light_area;
  Camera camera;
};

struct Result {
  uint64_t seed, rng_state;
  Vec3 dir, weight, eval, eval_flat;
  double pdf, pdf_flat;
  bool delta;
  Ray camera;
  LightSample light;
  bool light_found;
  Hit smooth, sphere;
  bool sphere_found;
};

HD Vec3 random_direction(Rng& rng) {
  double z = 1.0 - 2.0 * rng.uniform();
  double r = ::sqrt(hd_max(0.0, 1.0 - z * z));
  double phi = 2.0 * material_impl::kPi * rng.uniform();
  return Vec3(r * ::cos(phi), r * ::sin(phi), z);
}

HD Result evaluate(const SceneArrays& s, int i) {
  Result out;
  out.seed = make_seed((uint64_t)i, (uint64_t)(i * 7 + 3));
  Rng rng(out.seed);

  // BSDF on a triangle with a bent shading normal, for every material type.
  const Material& m = s.materials[i % s.num_materials];
  int tri = (i * 131) % s.num_triangles;
  const Triangle& T = s.triangles[tri];
  Vec3 gn = normalize(cross(T.v1 - T.v0, T.v2 - T.v0));
  Vec3 sn = normalize(gn + random_direction(rng) * 0.3);
  if (i % 5 == 0) sn = gn;
  Vec3 wi = random_direction(rng);
  out.dir = material_impl::sample_bsdf(m, wi, sn, gn, rng, out.weight);
  out.eval = material_impl::eval_bsdf(m, wi, out.dir, sn, gn);
  out.pdf = material_impl::pdf_bsdf(m, wi, out.dir, sn, gn);
  Vec3 wo = random_direction(rng);
  out.eval_flat = material_impl::eval_bsdf(m, wi, wo, gn, gn);
  out.pdf_flat = material_impl::pdf_bsdf(m, wi, wo, gn, gn);
  out.delta = material_impl::is_delta_material(m.type);

  // Camera ray with jitter, including image corners.
  int px = (i * 37) % 64, py = (i * 53) % 48;
  out.camera = scene_impl::camera_ray(s.camera, px, py, 64, 48, rng.uniform(), rng.uniform());

  out.light_found = scene_impl::sample_light(s.lights, s.light_cdf, s.num_lights,
                                             s.total_light_area, s.triangles, s.materials, rng,
                                             out.light);

  // Interpolated normal at random barycentrics, including out-of-range ids.
  out.smooth.tri_id = (i % 17 == 0) ? s.num_normals + i : tri;
  double u = rng.uniform(), v = rng.uniform();
  if (u + v > 1.0) { u = 1.0 - u; v = 1.0 - v; }
  out.smooth.u = u;
  out.smooth.v = v;
  out.smooth.gn = gn;
  out.smooth.n = gn;
  scene_impl::apply_smooth_normal(s.tri_normals, s.num_normals, out.smooth);

  Ray ray{s.camera.eye, random_direction(rng)};
  out.sphere_found = scene_impl::intersect_spheres(s.spheres, s.num_spheres, ray, out.sphere);
  out.rng_state = rng.state;
  return out;
}

__global__ void evaluate_kernel(SceneArrays s, Result* results, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) results[i] = evaluate(s, i);
}

static void check_cuda(cudaError_t error) {
  if (error != cudaSuccess) {
    fprintf(stderr, "CUDA error: %s\n", cudaGetErrorString(error));
    std::abort();
  }
}

template <class T>
static T* to_device(const std::vector<T>& v) {
  T* p = nullptr;
  check_cuda(cudaMalloc(&p, v.size() * sizeof(T)));
  check_cuda(cudaMemcpy(p, v.data(), v.size() * sizeof(T), cudaMemcpyHostToDevice));
  return p;
}

// Transcendentals may differ by a few ulp between libm and CUDA.
static void check(double a, double b) {
  assert(a == b || ::fabs(a - b) <= 1e-9 * (1.0 + ::fabs(a)));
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
  assert(a.material == b.material);
  assert(a.is_triangle == b.is_triangle);
}

int main() {
  Scene mesh = build_scene(1, 2);    // lights, vertex normals, all materials
  Scene spheres = build_scene(0, 0); // analytic spheres
  assert(!mesh.lights.empty() && !spheres.spheres.empty());

  SceneArrays host{mesh.materials.data(), mesh.triangles.data(), mesh.tri_normals.data(),
                   mesh.lights.data(), mesh.light_cdf.data(), spheres.spheres.data(),
                   (int)mesh.materials.size(), (int)mesh.triangles.size(),
                   (int)mesh.tri_normals.size(), (int)mesh.lights.size(),
                   (int)spheres.spheres.size(), mesh.total_light_area, mesh.camera};
  SceneArrays device = host;
  device.materials = to_device(mesh.materials);
  device.triangles = to_device(mesh.triangles);
  device.tri_normals = to_device(mesh.tri_normals);
  device.lights = to_device(mesh.lights);
  device.light_cdf = to_device(mesh.light_cdf);
  device.spheres = to_device(spheres.spheres);

  // The CPU wrappers must agree exactly with the shared implementations.
  Rng a(make_seed(1, 2)), b(make_seed(1, 2));
  LightSample la, lb;
  assert(mesh.sample_light(a, la) ==
         scene_impl::sample_light(host.lights, host.light_cdf, host.num_lights,
                                  host.total_light_area, host.triangles, host.materials, b, lb));
  assert(a.state == b.state && la.p.x == lb.p.x && la.p.y == lb.p.y && la.p.z == lb.p.z);
  Ray ca = mesh.camera.generate_ray(3, 4, 64, 48, 0.25, 0.75);
  Ray cb = scene_impl::camera_ray(mesh.camera, 3, 4, 64, 48, 0.25, 0.75);
  assert(ca.d.x == cb.d.x && ca.d.y == cb.d.y && ca.d.z == cb.d.z);

  const int n = 20000;
  Result* device_results = nullptr;
  check_cuda(cudaMalloc(&device_results, n * sizeof(Result)));
  evaluate_kernel<<<(n + 127) / 128, 128>>>(device, device_results, n);
  check_cuda(cudaGetLastError());
  check_cuda(cudaDeviceSynchronize());
  std::vector<Result> results(n);
  check_cuda(cudaMemcpy(results.data(), device_results, n * sizeof(Result),
                        cudaMemcpyDeviceToHost));

  int lights_found = 0, spheres_found = 0;
  for (int i = 0; i < n; i++) {
    Result h = evaluate(host, i);
    const Result& d = results[i];
    assert(h.seed == d.seed);
    assert(h.rng_state == d.rng_state);  // same number of random values consumed
    check(h.dir, d.dir);
    check(h.weight, d.weight);
    check(h.eval, d.eval);
    check(h.pdf, d.pdf);
    check(h.eval_flat, d.eval_flat);
    check(h.pdf_flat, d.pdf_flat);
    assert(h.delta == d.delta);
    check(h.camera.o, d.camera.o);
    check(h.camera.d, d.camera.d);
    assert(h.light_found == d.light_found);
    check(h.light.p, d.light.p);
    check(h.light.n, d.light.n);
    check(h.light.emission, d.light.emission);
    check(h.light.pdf_area, d.light.pdf_area);
    check(h.smooth, d.smooth);
    assert(h.sphere_found == d.sphere_found);
    if (h.sphere_found) check(h.sphere, d.sphere);
    lights_found += h.light_found;
    spheres_found += h.sphere_found;
  }
  assert(lights_found == n && spheres_found > 0);

  check_cuda(cudaFree(device_results));
  check_cuda(cudaFree(const_cast<Sphere*>(device.spheres)));
  check_cuda(cudaFree(const_cast<double*>(device.light_cdf)));
  check_cuda(cudaFree(const_cast<AreaLight*>(device.lights)));
  check_cuda(cudaFree(const_cast<TriangleNormals*>(device.tri_normals)));
  check_cuda(cudaFree(const_cast<Triangle*>(device.triangles)));
  check_cuda(cudaFree(const_cast<Material*>(device.materials)));
  printf("Shared shading checks passed for %d cases (%d sphere hits)\n", n, spheres_found);
}
