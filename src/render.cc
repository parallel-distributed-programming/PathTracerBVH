#include "render.h"

// Rescaling avoids overflow when a light is very small or seen at grazing angles.
static double mis_power2(double a, double b) {
  if (a <= 0.0) return 0.0;
  if (b <= 0.0) return 1.0;
  if (a == b) return 0.5;
  if (a > b) {
    double ratio = b / a;
    return 1.0 / (1.0 + ratio * ratio);
  }
  double ratio = a / b;
  return ratio * ratio / (1.0 + ratio * ratio);
}

Vec3 trace_path(const Scene& scene, Ray r, const RenderParams& p, Rng& rng, uint64_t& rays) {
  Vec3 throughput(1, 1, 1);
  Vec3 radiance;
  double prev_bsdf_pdf = 0.0;
  bool prev_specular = true;
  Vec3 prev_p = r.o;
  for (int depth = 0; depth < p.max_depth; depth++) {
    Hit hit;
    rays++;
    if (!scene.intersect(r, hit)) {
      // The environment is not sampled by NEE, so it keeps its full contribution.
      radiance += throughput * scene.background;
      break;
    }
    const Material& m = scene.materials[hit.material];
    double emission_weight = 1.0;
    bool area_light = hit.is_triangle && m.type == MaterialType::Light;
    double cos_light = dot(hit.gn, -r.d);
    if (area_light && cos_light <= 0.0) {
      emission_weight = 0.0;  // Triangle lights emit on their outward side only.
    } else if (area_light && !prev_specular && scene.total_light_area > 0.0) {
      Vec3 to_light = hit.p - prev_p;
      double dist = length(to_light);
      double cosine = dot(hit.gn, -to_light / dist);
      double pdf_light = dist * dist / (cosine * scene.total_light_area);
      emission_weight = mis_power2(prev_bsdf_pdf, pdf_light);
    }
    radiance += throughput * m.emission * emission_weight;
    if (m.type == MaterialType::Light) break;

    // NEE must obey the same path-length limit as an emitter hit by continuation.
    if (depth + 1 < p.max_depth && !is_delta_material(m.type) && scene.total_light_area > 0.0) {
      LightSample light;
      if (scene.sample_light(rng, light)) {
        Vec3 to_light = light.p - hit.p;
        double dist = length(to_light);
        if (dist > 2.0 * kEps) {
          Vec3 dir = to_light / dist;
          Vec3 nf = dot(r.d, hit.gn) < 0.0 ? hit.gn : -hit.gn;
          double cos_surf = dot(nf, dir);
          double cos_emitter = dot(light.n, -dir);
          if (cos_surf > 0.0 && cos_emitter > 0.0) {
            double pdf_light = light.pdf_area * dist * dist / cos_emitter;
            if (pdf_light > 0.0 && std::isfinite(pdf_light)) {
              Hit shadow_hit;
              Vec3 shadow_o = hit.p + nf * kEps;
              Vec3 shadow_delta = light.p - shadow_o;
              double shadow_dist = length(shadow_delta);
              shadow_hit.t = shadow_dist - kEps;
              rays++;
              if (!scene.intersect(Ray{shadow_o, shadow_delta / shadow_dist}, shadow_hit)) {
                double w = mis_power2(pdf_light, pdf_bsdf(m, r.d, dir, hit.n, hit.gn));
                radiance += throughput * eval_bsdf(m, r.d, dir, hit.n, hit.gn) * light.emission *
                            (cos_surf * w / pdf_light);
              }
            }
          }
        }
      }
    }

    Vec3 weight;
    Vec3 dir = sample_bsdf(m, r.d, hit.n, hit.gn, rng, weight);
    prev_specular = is_delta_material(m.type);
    prev_bsdf_pdf = pdf_bsdf(m, r.d, dir, hit.n, hit.gn);
    throughput *= weight;

    // Russian roulette: terminate dim paths randomly, boost survivors (unbiased)
    if (depth >= p.rr_depth) {
      double q = std::min(max_component(throughput), 0.95);
      if (q <= 0.0 || rng.uniform() >= q) break;
      throughput *= 1.0 / q;
    }
    prev_p = hit.p;
    r.o = hit.p + hit.gn * (dot(dir, hit.gn) >= 0.0 ? kEps : -kEps);
    r.d = dir;
  }
  return radiance;
}

Vec3 render_pixel(const Scene& scene, const RenderParams& p, int px, int py, uint64_t& rays) {
  uint64_t pixel = (uint64_t)py * p.width + px;
  Vec3 sum;
  for (int s = 0; s < p.spp; s++) {
    Rng rng(make_seed(pixel, s));
    double jx = rng.uniform(), jy = rng.uniform();  // anti-aliasing jitter
    Ray r = scene.camera.generate_ray(px, py, p.width, p.height, jx, jy);
    sum += trace_path(scene, r, p, rng, rays);
  }
  return sum / p.spp;
}
 
std::vector<Vec3> render(const Scene& scene, const RenderParams& p, uint64_t& rays) {
  std::vector<Vec3> img(p.width * p.height);
  rays = 0; 
  // Rows run in parallel: each pixel is written by exactly one thread,
  // and per-thread ray counts are summed by the reduction.
#ifdef _OPENMP
  #pragma omp parallel for schedule(dynamic, 1) reduction(+:rays)
#endif
  for (int py = 0; py < p.height; py++) {
    for (int px = 0; px < p.width; px++) {
      uint64_t pixel = (uint64_t)py * p.width + px;
      img[pixel] = render_pixel(scene, p, px, py, rays);
    }
  }
  return img;
}
