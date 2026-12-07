// scene_impl.h : camera, light sampling and shading-normal code shared by the
// CPU and CUDA renderers. The Scene methods in scene.cc are thin wrappers over
// these functions; kernels call them with device pointers.
#pragma once
#include "scene.h"

namespace scene_impl {

constexpr double kPi = 3.14159265358979323846;

HD inline Ray camera_ray(const Camera& cam, int px, int py, int width, int height,
                         double jx, double jy) {
  Vec3 f = normalize(cam.look_at - cam.eye);
  Vec3 r = normalize(cross(f, cam.up));
  Vec3 u = cross(r, f);
  double h = ::tan(cam.vfov_deg * kPi / 360.0);
  double aspect = (double)width / height;
  double sx = (2.0 * (px + jx) / width - 1.0) * aspect * h;
  double sy = (1.0 - 2.0 * (py + jy) / height) * h;
  Ray ray;
  ray.o = cam.eye;
  ray.d = normalize(f + r * sx + u * sy);
  return ray;
}

// Index of the first CDF entry greater than target (std::upper_bound).
HD inline int upper_bound_index(const double* cdf, int n, double target) {
  int lo = 0, count = n;
  while (count > 0) {
    int step = count / 2;
    int mid = lo + step;
    if (!(target < cdf[mid])) {
      lo = mid + 1;
      count -= step + 1;
    } else {
      count = step;
    }
  }
  return lo;
}

// Area-proportional triangle light sample; see Scene::sample_light.
HD inline bool sample_light(const AreaLight* lights, const double* light_cdf, int num_lights,
                            double total_light_area, const Triangle* triangles,
                            const Material* materials, Rng& rng, LightSample& sample) {
  sample = LightSample();
  if (total_light_area <= 0.0) return false;
  double target = rng.uniform() * total_light_area;
  int i = upper_bound_index(light_cdf, num_lights, target);
  if (i > num_lights - 1) i = num_lights - 1;
  const AreaLight& light = lights[i];
  const Triangle& tri = triangles[light.triangle];
  double u = ::sqrt(rng.uniform());
  double v = rng.uniform();
  sample.p = tri.v0 * (1.0 - u) + tri.v1 * (u * (1.0 - v)) + tri.v2 * (u * v);
  sample.n = light.normal;
  sample.emission = materials[tri.material].emission;
  sample.pdf_area = 1.0 / total_light_area;
  return true;
}

// Analytic spheres are few, so they are tested linearly after the BVH.
HD inline bool intersect_spheres(const Sphere* spheres, int num_spheres, const Ray& r, Hit& hit) {
  bool found = false;
  for (int i = 0; i < num_spheres; i++) found |= ::intersect(r, spheres[i], hit);
  return found;
}

// Replace hit.n by the interpolated vertex normal of a triangle hit.
HD inline void apply_smooth_normal(const TriangleNormals* tri_normals, int num_normals, Hit& hit) {
  if (hit.tri_id < 0 || hit.tri_id >= num_normals) return;
  const TriangleNormals& tn = tri_normals[hit.tri_id];
  Vec3 sn = tn.n0 * (1.0 - hit.u - hit.v) + tn.n1 * hit.u + tn.n2 * hit.v;
  double len = length(sn);
  if (len > 0.0 && hd_isfinite(len)) hit.n = sn / len;
  if (dot(hit.n, hit.gn) < 0.0) hit.n = -hit.n;
}

}  // namespace scene_impl
