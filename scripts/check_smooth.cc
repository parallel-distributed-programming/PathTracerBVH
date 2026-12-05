// g++ -std=c++17 -O2 -Wall -Wextra -Isrc/include scripts/check_smooth.cc
//   src/scene.cc src/bvh.cc src/material.cc -o /tmp/check-smooth
#include "scene.h"
#include <cassert>
#include <cstdio>
#include <type_traits>

static void close(double a, double b, double eps = 1e-10) {
  assert(std::isfinite(a) && std::fabs(a - b) < eps);
}
static void close(Vec3 a, Vec3 b, double eps = 1e-10) {
  close(length(a - b), 0, eps);
}

static void check_geometry() {
  struct CompactTriangle { Vec3 v0, v1, v2; int material; };
  static_assert(sizeof(Triangle) == sizeof(CompactTriangle), "Triangle must remain compact");
  static_assert(std::is_trivially_copyable<TriangleNormals>::value, "Normals must be copyable");
  static_assert(std::is_trivially_copyable<Hit>::value, "Hits must be device copyable");
  Triangle tri{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, 0};
  Ray ray{{0.2, 0.3, 1}, {0, 0, -1}};
  Hit h;
  assert(intersect(ray, tri, h));
  close(h.u, 0.2); close(h.v, 0.3);
  close(h.gn, {0, 0, 1}); close(h.n, h.gn);
  Scene s;
  s.triangles = {tri};
  s.tri_normals = {{{0, 0, 1}, normalize({1, 0, 1}), normalize({0, 1, 1})}};
  s.bvh.build(s.triangles, 4);
  h = Hit();
  assert(s.intersect(ray, h) && h.tri_id == 0);
  Vec3 expected = normalize(s.tri_normals[0].n0 * 0.5 + s.tri_normals[0].n1 * 0.2 + s.tri_normals[0].n2 * 0.3);
  close(h.n, expected); close(h.gn, {0, 0, 1});
  // A bounded miss must preserve the caller's closest hit.
  Hit bounded; bounded.t = 0.1;
  assert(!s.intersect(ray, bounded)); close(bounded.t, 0.1);
  s.spheres.push_back({{0.2, 0.3, 0.5}, 0.1, 0});
  h = Hit(); assert(s.intersect(ray, h));
  assert(h.tri_id == -1 && !h.is_triangle); close(h.n, h.gn);
  s.spheres.clear();
  s.tri_normals[0] = {{0, 0, -1}, {0, 0, -1}, {0, 0, -1}};
  h = Hit(); assert(s.intersect(ray, h)); close(h.n, h.gn);
  s.tri_normals[0] = {};
  h = Hit(); assert(s.intersect(ray, h)); close(h.n, h.gn);
  s.tri_normals.clear();
  h = Hit(); assert(s.intersect(ray, h)); close(h.n, h.gn);
  // Both triangles in a leaf must participate, even after the first succeeds.
  s.triangles = {tri, {{0, 0, 0.5}, {1, 0, 0.5}, {0, 1, 0.5}, 0}};
  s.bvh.build(s.triangles, 4);
  h = Hit(); assert(s.intersect(ray, h) && h.tri_id == 1); close(h.t, 0.5);
}

static void check_builders() {
  for (int scene : {0, 1, 2}) {
    Scene s = build_scene(scene, 2);
    assert(s.triangles.size() == s.tri_normals.size());
    for (size_t i = 0; i < s.triangles.size(); i++) {
      const Triangle& t = s.triangles[i];
      Vec3 gn = normalize(cross(t.v1 - t.v0, t.v2 - t.v0));
      const TriangleNormals& n = s.tri_normals[i];
      for (Vec3 sn : {n.n0, n.n1, n.n2}) {
        close(length(sn), 1);
        assert(dot(gn, sn) > 0);
      }
    }
  }
  Scene sphere;
  Vec3 center{0.2, -0.3, 0.1};
  add_icosphere(sphere, center, 0.7, 1, 0);
  sphere.bvh.build(sphere.triangles, 4);
  Hit hit;
  assert(sphere.intersect({center + Vec3(0.13, 0.27, 3), {0, 0, -1}}, hit));
  close(hit.n, normalize(hit.p - center));
  assert(length(hit.n - hit.gn) > 1e-3);
}

static void check_diffuse() {
  const double pi = std::acos(-1.0);
  Material m{MaterialType::Diffuse, {0.7, 0.5, 0.3}, {}, 1};
  Vec3 gn{0, 1, 0}, wi{0, -1, 0}, sn = normalize({0.98, 0.2, 0});
  double integral = 0, moment = 0;
  const int nz = 400, np = 800;
  for (int i = 0; i < nz; i++) for (int j = 0; j < np; j++) {
    double z = (i + 0.5) / nz;
    double phi = (j + 0.5) * 2 * pi / np;
    Vec3 wo{std::sqrt(1 - z * z) * std::cos(phi), z, std::sqrt(1 - z * z) * std::sin(phi)};
    double density = pdf_bsdf(m, wi, wo, sn, gn);
    integral += density * 2 * pi / (nz * np);
    moment += density * z * 2 * pi / (nz * np);
    if (density > 0) close(eval_bsdf(m, wi, wo, sn, gn) * z / density, m.albedo, 1e-9);
    else close(eval_bsdf(m, wi, wo, sn, gn), {});
  }
  close(integral, 1, 1e-4);
  Rng rng(5432);
  double observed = 0;
  for (int i = 0; i < 200000; i++) {
    Vec3 weight;
    Vec3 dir = sample_bsdf(m, wi, sn, gn, rng, weight);
    assert(dot(dir, gn) > 0 && pdf_bsdf(m, wi, dir, sn, gn) > 0);
    close(length(dir), 1); close(weight, m.albedo);
    observed += dot(dir, gn) / 200000;
  }
  close(observed, moment, 0.004);
  printf("folded diffuse PDF integral %.8f, cosine moment %.8f (sampled %.8f)\n", integral, moment, observed);
}

static void check_delta() {
  Vec3 gn{0, 1, 0};
  for (Vec3 sn : {gn, normalize({0.98, 0.2, 0}), normalize({-0.98, 0.2, 0})}) {
    for (Vec3 wi : {Vec3(0, -1, 0), normalize({1, -0.01, 0}), normalize({1, 0.01, 0})}) {
      Vec3 face = dot(wi, gn) < 0 ? gn : -gn;
      for (MaterialType type : {MaterialType::Mirror, MaterialType::Glass}) {
        Material m{type, {1, 1, 1}, {}, 1.5};
        Rng rng(1234);
        for (int i = 0; i < 100; i++) {
          Vec3 weight;
          Vec3 dir = sample_bsdf(m, wi, sn, gn, rng, weight);
          close(length(dir), 1);
          close(weight, {1, 1, 1});
          assert(std::fabs(dot(dir, face)) > 0);
          if (type == MaterialType::Mirror) assert(dot(dir, face) > 0);
        }
      }
    }
  }
  Material glass{MaterialType::Glass, {1, 1, 1}, {}, 1.5};
  Rng rng(42); Vec3 weight;
  Vec3 wi = normalize({1, 0.2, 0});
  Vec3 tir = sample_bsdf(glass, wi, gn, gn, rng, weight);
  assert(dot(tir, gn) < 0); // Exiting glass at this angle must reflect internally.
  // Inside/outside uses geometry even when the supplied shading normal is flipped.
  Rng a(42), b(42);
  close(sample_bsdf(glass, {0, -1, 0}, gn, gn, a, weight),
        sample_bsdf(glass, {0, -1, 0}, -gn, gn, b, weight));
}

int main() {
  check_geometry();
  check_builders();
  check_diffuse();
  check_delta();
  puts("Smooth shading checks passed");
}
