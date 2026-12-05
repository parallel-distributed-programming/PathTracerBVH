#include "scene.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <map>
#include <chrono>

static const double kPi = 3.14159265358979323846;

Ray Camera::generate_ray(int px, int py, int width, int height, double jx, double jy) const {
  Vec3 f = normalize(look_at - eye);
  Vec3 r = normalize(cross(f, up));
  Vec3 u = cross(r, f);
  double h = std::tan(vfov_deg * kPi / 360.0);
  double aspect = (double)width / height;
  double sx = (2.0 * (px + jx) / width - 1.0) * aspect * h;
  double sy = (1.0 - 2.0 * (py + jy) / height) * h;
  Ray ray;
  ray.o = eye;
  ray.d = normalize(f + r * sx + u * sy);
  return ray;
}

int Scene::add_material(const Material& m) {
  materials.push_back(m);
  return (int)materials.size() - 1;
}

void Scene::build_lights() {
  lights.clear();
  light_cdf.clear();
  total_light_area = 0.0;
  for (size_t i = 0; i < triangles.size(); i++) {
    const Triangle& tri = triangles[i];
    const Material& m = materials[tri.material];
    if (m.type != MaterialType::Light || max_component(m.emission) <= 0.0) continue;
    Vec3 n = cross(tri.v1 - tri.v0, tri.v2 - tri.v0);
    double twice_area = length(n);
    if (!(twice_area > 0.0) || !std::isfinite(twice_area)) continue;
    double area = 0.5 * twice_area;
    lights.push_back({(int)i, n / twice_area, area});
    total_light_area += area;
    light_cdf.push_back(total_light_area);
  }
}

bool Scene::sample_light(Rng& rng, LightSample& sample) const {
  sample = LightSample();
  if (total_light_area <= 0.0) return false;
  double target = rng.uniform() * total_light_area;
  auto it = std::upper_bound(light_cdf.begin(), light_cdf.end(), target);
  size_t i = std::min((size_t)(it - light_cdf.begin()), lights.size() - 1);
  const AreaLight& light = lights[i];
  const Triangle& tri = triangles[light.triangle];
  double u = std::sqrt(rng.uniform());
  double v = rng.uniform();
  sample.p = tri.v0 * (1.0 - u) + tri.v1 * (u * (1.0 - v)) + tri.v2 * (u * v);
  sample.n = light.normal;
  sample.emission = materials[tri.material].emission;
  sample.pdf_area = 1.0 / total_light_area;
  return true;
}

bool Scene::intersect(const Ray& r, Hit& hit) const {
  bool found = bvh.intersect(r, triangles, hit);
  for (const Sphere& s : spheres) found |= ::intersect(r, s, hit);
  if (found && hit.tri_id >= 0 && hit.tri_id < static_cast<int>(tri_normals.size())) {
    const TriangleNormals& tn = tri_normals[hit.tri_id];
    Vec3 sn = tn.n0 * (1.0 - hit.u - hit.v) + tn.n1 * hit.u + tn.n2 * hit.v;
    double len = length(sn);
    if (len > 0.0 && std::isfinite(len)) hit.n = sn / len;
    if (dot(hit.n, hit.gn) < 0.0) hit.n = -hit.n;
  }
  return found;
}

void add_quad(Scene& s, Vec3 a, Vec3 b, Vec3 c, Vec3 d, int mat) {
  // Missing normals on manually supplied triangles retain geometric shading.
  s.tri_normals.resize(s.triangles.size());
  s.triangles.push_back({a, b, c, mat});
  s.triangles.push_back({a, c, d, mat});
  Vec3 n0 = cross(b - a, c - a), n1 = cross(c - a, d - a);
  if (length(n0) > 0.0) n0 = normalize(n0);
  if (length(n1) > 0.0) n1 = normalize(n1);
  s.tri_normals.push_back({n0, n0, n0});
  s.tri_normals.push_back({n1, n1, n1});
}

// Start from an icosahedron, split every triangle into 4 `subdiv` times and
// push the vertices onto the sphere.
void add_icosphere(Scene& s, Vec3 center, double r, int subdiv, int mat) {
  const double t = (1.0 + std::sqrt(5.0)) / 2.0;
  std::vector<Vec3> v = {
      {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
      {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
  for (Vec3& p : v) p = normalize(p);
  std::vector<std::array<int, 3>> f = {
      {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
      {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
      {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
  for (int level = 0; level < subdiv; level++) {
    std::map<std::pair<int, int>, int> mid_cache;
    auto midpoint = [&](int a, int b) {
      std::pair<int, int> key(std::min(a, b), std::max(a, b));
      auto it = mid_cache.find(key);
      if (it != mid_cache.end()) return it->second;
      v.push_back(normalize(v[a] + v[b]));
      return mid_cache[key] = (int)v.size() - 1;
    };
    std::vector<std::array<int, 3>> nf;
    nf.reserve(f.size() * 4);
    for (auto& tri : f) {
      int a = midpoint(tri[0], tri[1]), b = midpoint(tri[1], tri[2]), c = midpoint(tri[2], tri[0]);
      nf.push_back({tri[0], a, c});
      nf.push_back({tri[1], b, a});
      nf.push_back({tri[2], c, b});
      nf.push_back({a, b, c});
    }
    f.swap(nf);
  }
  s.tri_normals.resize(s.triangles.size());
  for (auto& tri : f) {
    TriangleNormals normals{v[tri[0]], v[tri[1]], v[tri[2]]};
    Triangle T{center + v[tri[0]] * r, center + v[tri[1]] * r, center + v[tri[2]] * r, mat};
    // make sure the winding gives an outward normal (needed for glass)
    Vec3 n = cross(T.v1 - T.v0, T.v2 - T.v0);
    if (dot(n, T.v0 - center) < 0) {
      std::swap(T.v1, T.v2);
      std::swap(normals.n1, normals.n2);
    }
    s.triangles.push_back(T);
    s.tri_normals.push_back(normals);
  }
}

// Cornell box: x in [-1,1], y in [0,2], z in [-1,1], open towards +z (camera side)
static void add_cornell_box(Scene& s) {
  int white = s.add_material({MaterialType::Diffuse, Vec3(0.73, 0.73, 0.73), Vec3(), 1.0});
  int red = s.add_material({MaterialType::Diffuse, Vec3(0.65, 0.05, 0.05), Vec3(), 1.0});
  int green = s.add_material({MaterialType::Diffuse, Vec3(0.12, 0.45, 0.15), Vec3(), 1.0});
  int light = s.add_material({MaterialType::Light, Vec3(), Vec3(5.0, 5.0, 5.0), 1.0});
  add_quad(s, {-1, 0, 1}, {1, 0, 1}, {1, 0, -1}, {-1, 0, -1}, white);     // floor
  add_quad(s, {-1, 2, -1}, {1, 2, -1}, {1, 2, 1}, {-1, 2, 1}, white);     // ceiling
  add_quad(s, {-1, 0, -1}, {1, 0, -1}, {1, 2, -1}, {-1, 2, -1}, white);   // back
  add_quad(s, {-1, 0, 1}, {-1, 0, -1}, {-1, 2, -1}, {-1, 2, 1}, red);     // left
  add_quad(s, {1, 0, -1}, {1, 0, 1}, {1, 2, 1}, {1, 2, -1}, green);       // right
  add_quad(s, {-0.5, 1.99, -0.5}, {0.5, 1.99, -0.5}, {0.5, 1.99, 0.5}, {-0.5, 1.99, 0.5}, light);
  s.background = Vec3();
  s.camera = {Vec3(0, 1, 3.4), Vec3(0, 1, 0), Vec3(0, 1, 0), 40.0};
}

Scene build_scene(int scene_id, int detail, const BVHBuildOptions& bvh_options,
                  SceneBuildTimings* timings) {
  using Clock = std::chrono::steady_clock;
  const auto scene_start = Clock::now();
  Scene s;
  if (scene_id == 0 || scene_id == 1) {
    add_cornell_box(s);
    int diffuse = s.add_material({MaterialType::Diffuse, Vec3(0.73, 0.73, 0.73), Vec3(), 1.0});
    int mirror = s.add_material({MaterialType::Mirror, Vec3(0.95, 0.95, 0.95), Vec3(), 1.0});
    int glass = s.add_material({MaterialType::Glass, Vec3(1, 1, 1), Vec3(), 1.5});
    Vec3 c[3] = {Vec3(-0.5, 0.4, -0.45), Vec3(0.5, 0.4, -0.3), Vec3(0.0, 0.3, 0.45)};
    double r[3] = {0.4, 0.4, 0.3};
    int m[3] = {diffuse, mirror, glass};
    for (int i = 0; i < 3; i++) {
      if (scene_id == 0) s.spheres.push_back({c[i], r[i], m[i]});
      else add_icosphere(s, c[i], r[i], detail, m[i]);
    }
  } else if (scene_id == 2) {
    int white = s.add_material({MaterialType::Diffuse, Vec3(1, 1, 1), Vec3(), 1.0});
    add_icosphere(s, Vec3(0, 0, 0), 1.0, detail, white);
    s.background = Vec3(1, 1, 1);
    s.camera = {Vec3(0, 0, 4), Vec3(0, 0, 0), Vec3(0, 1, 0), 40.0};
  } else {
    fprintf(stderr, "unknown scene id %d\n", scene_id);
    exit(1);
  }
  s.build_lights();
  const auto bvh_start = Clock::now();
  s.bvh.build(s.triangles, 4, bvh_options);
  const auto bvh_end = Clock::now();
  if (timings) {
    timings->scene_seconds = std::chrono::duration<double>(bvh_start - scene_start).count();
    timings->bvh_seconds = std::chrono::duration<double>(bvh_end - bvh_start).count();
  }
  return s;
}
