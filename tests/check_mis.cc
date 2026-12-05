// Standalone regression checks; see README for the build command.
#include "render.h"
#include <cassert>
#include <cmath>
#include <cstdio>

static void close(double a, double b, double eps = 1e-12) {
  assert(std::isfinite(a) && std::fabs(a - b) <= eps);
}

static void prepare(Scene& s) {
  s.bvh.build(s.triangles, 4);
  s.build_lights();
}

static Scene direct_scene(MaterialType type = MaterialType::Diffuse) {
  Scene s;
  s.add_material({type, Vec3(1, 1, 1), Vec3(), 1.5});
  s.add_material({MaterialType::Light, Vec3(), Vec3(3, 3, 3), 1});
  add_quad(s, {-10, 0, -10}, {-10, 0, 10}, {10, 0, 10}, {10, 0, -10}, 0);
  add_quad(s, {-1, 2, -1}, {1, 2, -1}, {1, 2, 1}, {-1, 2, 1}, 1);
  prepare(s);
  return s;
}

static void check_sampling() {
  Scene s;
  LightSample sample;
  Rng empty_rng(123), unchanged = empty_rng;
  assert(!s.sample_light(empty_rng, sample));
  assert(empty_rng.state == unchanged.state && sample.pdf_area == 0);
  s.add_material({MaterialType::Light, Vec3(), Vec3(1, 1, 1), 1});
  s.add_material({MaterialType::Light, Vec3(), Vec3(2, 2, 2), 1});
  s.add_material({MaterialType::Light, Vec3(), Vec3(), 1});
  s.triangles = {{{0, 0, 0}, {2, 0, 0}, {0, 1, 0}, 0},
                 {{10, 0, 0}, {16, 0, 0}, {10, 1, 0}, 1},
                 {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 0},
                 {{0, 0, 0}, {20, 0, 0}, {0, 20, 0}, 2}};
  s.build_lights();
  s.build_lights();  // Rebuilding must not accumulate stale entries.
  assert(s.lights.size() == 2);
  close(s.total_light_area, 4);
  Rng rng(42);
  int first = 0;
  Vec3 centers[2];
  int counts[2] = {};
  for (int i = 0; i < 100000; i++) {
    assert(s.sample_light(rng, sample));
    close(sample.pdf_area, 0.25);
    close(sample.n.z, 1);
    int j = sample.emission.x == 1 ? 0 : 1;
    if (j == 0) first++;
    double x = (sample.p.x - (j ? 10 : 0)) / (j ? 6 : 2);
    assert(x >= 0 && sample.p.y >= 0 && x + sample.p.y <= 1.0 + 1e-12);
    centers[j] += sample.p;
    counts[j]++;
  }
  assert(std::abs(first - 25000) < 700);
  for (int j = 0; j < 2; j++) {
    Vec3 c = centers[j] / counts[j];
    close(c.x, j ? 12.0 : 2.0 / 3, 0.025);
    close(c.y, 1.0 / 3, 0.01);
  }
}

static void check_bsdf() {
  Material m{MaterialType::Diffuse, Vec3(0.6, 0.6, 0.6), Vec3(), 1};
  Vec3 n(0, 1, 0), wi(0, -1, 0);
  const double pi = std::acos(-1.0);
  close(eval_bsdf(m, wi, n, n).x, 0.6 / pi);
  close(pdf_bsdf(m, wi, n, n), 1.0 / pi);
  close(pdf_bsdf(m, -wi, -n, n), 1.0 / pi);
  close(pdf_bsdf(m, wi, -n, n), 0);
  close(eval_bsdf(m, wi, -n, n).x, 0);
  Rng rng(43);
  for (int i = 0; i < 1000; i++) {
    Vec3 weight;
    Vec3 wo = sample_bsdf(m, wi, n, rng, weight);
    close(eval_bsdf(m, wi, wo, n).x * dot(wo, n) / pdf_bsdf(m, wi, wo, n), weight.x);
  }
  for (auto type : {MaterialType::Mirror, MaterialType::Glass, MaterialType::Light}) {
    m.type = type;
    assert(is_delta_material(type) == (type != MaterialType::Light));
    close(pdf_bsdf(m, wi, n, n), 0);
    close(eval_bsdf(m, wi, n, n).x, 0);
  }
}

static double trace(const Scene& s, Ray ray, int depth = 2, uint64_t seed = 10) {
  RenderParams p;
  p.max_depth = depth;
  Rng rng(seed);
  uint64_t rays = 0;
  return trace_path(s, ray, p, rng, rays).x;
}

static void check_paths() {
  Scene s = direct_scene();
  Ray down{{0, 1, 0}, {0, -1, 0}};
  close(trace(s, {{0, 1, 0}, {0, 1, 0}}), 3); // Camera sees front of light.
  close(trace(s, {{0, 3, 0}, {0, -1, 0}}), 0); // Back side never emits.
  close(trace(s, down, 1), 0); // NEE cannot extend the depth limit.
  Scene mirror = direct_scene(MaterialType::Mirror);
  close(trace(mirror, down), 3);
  Scene glass = direct_scene(MaterialType::Glass);
  glass.triangles.resize(2);
  add_quad(glass, {-1, -2, -1}, {-1, -2, 1}, {1, -2, 1}, {1, -2, -1}, 1);
  prepare(glass);
  Rng glass_rng(10);
  assert(glass_rng.uniform() > 0.04); // This seed selects transmission.
  close(trace(glass, down), 3);
  int black = s.add_material({MaterialType::Diffuse, Vec3(), Vec3(), 1});
  add_quad(s, {-10, 1, -10}, {-10, 1, 10}, {10, 1, 10}, {10, 1, -10}, black);
  prepare(s);
  for (uint64_t seed = 1; seed < 100; seed++) {
    close(trace(s, {{0, 0.5, 0}, {0, -1, 0}}, 2, seed), 0);
  }
  // An unsampled analytic emitter gets full BSDF weight even if triangle lights exist.
  s = direct_scene();
  s.spheres.push_back({{0, 0.5, 0}, 0.1, 1});
  close(trace(s, down), 3);
  Scene furnace = build_scene(2, 1);
  assert(furnace.lights.empty() && furnace.total_light_area == 0);
  close(trace(furnace, {{0, 0, 4}, {0, 0, -1}}, 8), 1);
}

struct Moments {
  double sum = 0, squares = 0;
  int count = 0;
  void add(double x) { assert(std::isfinite(x) && x >= 0); sum += x; squares += x * x; count++; }
  double mean() const { return sum / count; }
  double variance() const { return (squares - sum * sum / count) / (count - 1); }
  double stderr() const { return std::sqrt(variance() / count); }
};

static void check_statistics() {
  Scene s = direct_scene();
  RenderParams p;
  p.max_depth = 2;
  Moments mis, bsdf, roulette;
  for (uint64_t i = 0; i < 200000; i++) {
    Rng rng(make_seed(i, 17)), baseline_rng(make_seed(i, 29));
    uint64_t rays = 0;
    mis.add(trace_path(s, {{0, 1, 0}, {0, -1, 0}}, p, rng, rays).x);
    assert(rays == 3); // Camera, bounded shadow and continuation queries.
    RenderParams rr = p;
    rr.rr_depth = 0;
    Rng rr_rng(make_seed(i, 41));
    roulette.add(trace_path(s, {{0, 1, 0}, {0, -1, 0}}, rr, rr_rng, rays).x);
    Vec3 weight;
    Vec3 dir = sample_bsdf(s.materials[0], {0, -1, 0}, {0, 1, 0}, baseline_rng, weight);
    Hit hit;
    bool found = s.intersect({{0, 0, 0}, dir}, hit);
    bsdf.add(found ? s.materials[hit.material].emission.x * weight.x : 0.0);
  }
  // Independent midpoint quadrature of Le*cos(surface)*cos(light)/(pi*r^2).
  double expected = 0;
  const int n = 800;
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) {
    double x = -1 + (i + 0.5) * 2.0 / n;
    double z = -1 + (j + 0.5) * 2.0 / n;
    double r2 = x * x + z * z + 4;
    expected += 3 * 4 / (std::acos(-1.0) * r2 * r2) * 4 / (n * n);
  }
  assert(std::fabs(mis.mean() - expected) < 6 * mis.stderr() + 1e-6);
  assert(std::fabs(bsdf.mean() - expected) < 6 * bsdf.stderr() + 1e-6);
  assert(mis.variance() < bsdf.variance() * 0.25);
  assert(std::fabs(roulette.mean() - expected) < 6 * roulette.stderr() + 1e-6);
  printf("direct-light integral %.8f; MIS %.8f +/- %.8f, BSDF %.8f +/- %.8f (standard errors)\n",
         expected, mis.mean(), mis.stderr(), bsdf.mean(), bsdf.stderr());
  printf("variance ratio MIS/BSDF = %.5f\n", mis.variance() / bsdf.variance());
}

int main() {
  check_sampling();
  check_bsdf();
  check_paths();
  check_statistics();
  puts("MIS checks passed");
}
