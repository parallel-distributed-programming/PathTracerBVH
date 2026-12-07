// material_impl.h : BSDF implementations shared by the CPU and CUDA renderers.
// CPU code calls the out-of-line wrappers declared in material.h; kernels call
// these HD functions directly. Keep a single copy of each formula here.
#pragma once
#include "material.h"

namespace material_impl {

constexpr double kPi = 3.14159265358979323846;

HD inline Vec3 reflect(const Vec3& d, const Vec3& n) { return d - n * (2.0 * dot(d, n)); }

// cosine-weighted direction around n (pdf = cos(theta) / pi)
HD inline Vec3 sample_cosine_hemisphere(const Vec3& n, Rng& rng) {
  double r1 = rng.uniform(), r2 = rng.uniform();
  double phi = 2.0 * kPi * r1;
  double r = ::sqrt(r2);
  // orthonormal basis (t, b, n)
  Vec3 a = ::fabs(n.x) > 0.9 ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
  Vec3 t = normalize(cross(a, n));
  Vec3 b = cross(n, t);
  return normalize(t * (r * ::cos(phi)) + b * (r * ::sin(phi)) + n * ::sqrt(1.0 - r2));
}

HD inline bool is_delta_material(MaterialType type) {
  return type == MaterialType::Mirror || type == MaterialType::Glass;
}

// Use geometry for the medium boundary even when shading bends the normal.
HD inline Vec3 shading_frame(const Vec3& wi, const Vec3& sn, const Vec3& gn, Vec3& gn_face) {
  gn_face = dot(wi, gn) < 0.0 ? gn : -gn;
  Vec3 nf = dot(sn, gn_face) > 0.0 ? sn : -sn;
  return dot(wi, nf) >= 0.0 ? gn_face : nf;
}

HD inline double pdf_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn,
                          const Vec3& gn) {
  if (m.type != MaterialType::Diffuse) return 0.0;
  Vec3 gn_face;
  Vec3 nf = shading_frame(wi, sn, gn, gn_face);
  if (dot(wo, gn_face) <= 0.0) return 0.0;
  // Folding is many-to-one: add the density of the reflected preimage.
  Vec3 folded = reflect(wo, gn_face);
  return (hd_max(0.0, dot(wo, nf)) + hd_max(0.0, dot(folded, nf))) / kPi;
}

HD inline Vec3 eval_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn,
                         const Vec3& gn) {
  Vec3 gn_face = dot(wi, gn) < 0.0 ? gn : -gn;
  double cosine = dot(wo, gn_face);
  if (cosine <= 0.0) return Vec3();
  // f * geometric cosine / folded PDF remains albedo, preserving the furnace.
  return m.albedo * (material_impl::pdf_bsdf(m, wi, wo, sn, gn) / cosine);
}

HD inline Vec3 safe_reflection(const Vec3& wi, const Vec3& nf, const Vec3& gn_face) {
  Vec3 dir = reflect(wi, nf);
  double cosine = dot(dir, gn_face);
  if (cosine <= 0.0) dir = normalize(dir - gn_face * (cosine - 1e-4));
  return dir;
}

HD inline Vec3 sample_bsdf(const Material& m, const Vec3& wi, const Vec3& sn, const Vec3& gn,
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
      double cos_i = hd_clamp(-dot(wi, nf), 0.0, 1.0);
      double sin2_t = eta * eta * (1.0 - cos_i * cos_i);
      if (sin2_t >= 1.0) return safe_reflection(wi, nf, gn_face);
      double cos_t = ::sqrt(1.0 - sin2_t);
      double r0 = (1.0 - m.ior) / (1.0 + m.ior);
      r0 *= r0;
      double c = outside ? cos_i : cos_t;
      double fr = r0 + (1.0 - r0) * ::pow(1.0 - c, 5.0);
      if (rng.uniform() < fr) return safe_reflection(wi, nf, gn_face);
      Vec3 dir = normalize(wi * eta + nf * (eta * cos_i - cos_t));
      if (dot(dir, gn_face) >= 0.0) {
        // Recompute transmission at the actual boundary if the smooth normal
        // would send it back into the incident medium.
        cos_i = hd_clamp(-dot(wi, gn_face), 0.0, 1.0);
        sin2_t = eta * eta * (1.0 - cos_i * cos_i);
        if (sin2_t >= 1.0) return safe_reflection(wi, gn_face, gn_face);
        dir = normalize(wi * eta + gn_face * (eta * cos_i - ::sqrt(1.0 - sin2_t)));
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

}  // namespace material_impl
