#include "material.h"

static const double kPi = 3.14159265358979323846;

static Vec3 reflect(const Vec3& d, const Vec3& n) { return d - n * (2.0 * dot(d, n)); }

// cosine-weighted direction around n (pdf = cos(theta) / pi)
static Vec3 sample_cosine_hemisphere(const Vec3& n, Rng& rng) {
  double r1 = rng.uniform(), r2 = rng.uniform();
  double phi = 2.0 * kPi * r1;
  double r = std::sqrt(r2);
  // orthonormal basis (t, b, n)
  Vec3 a = std::fabs(n.x) > 0.9 ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
  Vec3 t = normalize(cross(a, n));
  Vec3 b = cross(n, t);
  return normalize(t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * std::sqrt(1.0 - r2));
}

bool is_delta_material(MaterialType type) {
  return type == MaterialType::Mirror || type == MaterialType::Glass;
}

// Use geometry for the medium boundary even when shading bends the normal.
static Vec3 shading_frame(const Vec3& wi, const Vec3& sn, const Vec3& gn, Vec3& gn_face) {
  gn_face = dot(wi, gn) < 0.0 ? gn : -gn;
  Vec3 nf = dot(sn, gn_face) > 0.0 ? sn : -sn;
  return dot(wi, nf) >= 0.0 ? gn_face : nf;
}

Vec3 eval_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn, const Vec3& gn) {
  Vec3 gn_face = dot(wi, gn) < 0.0 ? gn : -gn;
  double cosine = dot(wo, gn_face);
  if (cosine <= 0.0) return Vec3();
  // f * geometric cosine / folded PDF remains albedo, preserving the furnace.
  return m.albedo * (pdf_bsdf(m, wi, wo, sn, gn) / cosine);
}

double pdf_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn, const Vec3& gn) {
  if (m.type != MaterialType::Diffuse) return 0.0;
  Vec3 gn_face;
  Vec3 nf = shading_frame(wi, sn, gn, gn_face);
  if (dot(wo, gn_face) <= 0.0) return 0.0;
  // Folding is many-to-one: add the density of the reflected preimage.
  Vec3 folded = reflect(wo, gn_face);
  return (std::max(0.0, dot(wo, nf)) + std::max(0.0, dot(folded, nf))) / kPi;
}

Vec3 eval_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& n) {
  return eval_bsdf(m, wi, wo, n, n);
}

double pdf_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& n) {
  return pdf_bsdf(m, wi, wo, n, n);
}

static Vec3 safe_reflection(const Vec3& wi, const Vec3& nf, const Vec3& gn_face) {
  Vec3 dir = reflect(wi, nf);
  double cosine = dot(dir, gn_face);
  if (cosine <= 0.0) dir = normalize(dir - gn_face * (cosine - 1e-4));
  return dir;
}

Vec3 sample_bsdf(const Material& m, const Vec3& wi, const Vec3& sn, const Vec3& gn,
                 Rng& rng, Vec3& weight) {
  bool outside = dot(wi, gn) < 0.0;
  Vec3 gn_face;
  Vec3 nf = shading_frame(wi, sn, gn, gn_face);
  switch (m.type) {
    case MaterialType::Diffuse: {
      weight = m.albedo;
      Vec3 dir = sample_cosine_hemisphere(nf, rng);
      double cosine = dot(dir, gn_face);
      if (cosine < 0.0) dir = normalize(reflect(dir, gn_face));
      else if (cosine == 0.0) dir = gn_face;
      return dir;
    }
    case MaterialType::Mirror:
      weight = m.albedo;
      return safe_reflection(wi, nf, gn_face);
    case MaterialType::Glass: {
      weight = m.albedo;
      double eta = outside ? 1.0 / m.ior : m.ior;
      double cos_i = std::clamp(-dot(wi, nf), 0.0, 1.0);
      double sin2_t = eta * eta * (1.0 - cos_i * cos_i);
      if (sin2_t >= 1.0) return safe_reflection(wi, nf, gn_face);
      double cos_t = std::sqrt(1.0 - sin2_t);
      double r0 = (1.0 - m.ior) / (1.0 + m.ior);
      r0 *= r0;
      double c = outside ? cos_i : cos_t;
      double fr = r0 + (1.0 - r0) * std::pow(1.0 - c, 5.0);
      if (rng.uniform() < fr) return safe_reflection(wi, nf, gn_face);
      Vec3 dir = normalize(wi * eta + nf * (eta * cos_i - cos_t));
      if (dot(dir, gn_face) >= 0.0) {
        // Recompute transmission at the actual boundary if the smooth normal
        // would send it back into the incident medium.
        cos_i = std::clamp(-dot(wi, gn_face), 0.0, 1.0);
        sin2_t = eta * eta * (1.0 - cos_i * cos_i);
        if (sin2_t >= 1.0) return safe_reflection(wi, gn_face, gn_face);
        dir = normalize(wi * eta + gn_face * (eta * cos_i - std::sqrt(1.0 - sin2_t)));
        double cosine = dot(dir, gn_face);
        if (cosine >= 0.0) dir = normalize(dir - gn_face * (cosine + 1e-4));
      }
      return dir;
    }
    case MaterialType::Light:
    default:
      weight = Vec3();
      return Vec3(0, 1, 0);
  }
}

Vec3 sample_bsdf(const Material& m, const Vec3& wi, const Vec3& n, Rng& rng, Vec3& weight) {
  return sample_bsdf(m, wi, n, n, rng, weight);
}
