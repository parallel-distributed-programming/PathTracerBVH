// material.cc : CPU entry points; the formulas live in material_impl.h
#include "material_impl.h"

bool is_delta_material(MaterialType type) { return material_impl::is_delta_material(type); }

Vec3 eval_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn, const Vec3& gn) {
  return material_impl::eval_bsdf(m, wi, wo, sn, gn);
}

double pdf_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& sn, const Vec3& gn) {
  return material_impl::pdf_bsdf(m, wi, wo, sn, gn);
}

Vec3 eval_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& n) {
  return material_impl::eval_bsdf(m, wi, wo, n, n);
}

double pdf_bsdf(const Material& m, const Vec3& wi, const Vec3& wo, const Vec3& n) {
  return material_impl::pdf_bsdf(m, wi, wo, n, n);
}

Vec3 sample_bsdf(const Material& m, const Vec3& wi, const Vec3& sn, const Vec3& gn,
                 Rng& rng, Vec3& weight) {
  return material_impl::sample_bsdf(m, wi, sn, gn, rng, weight);
}

Vec3 sample_bsdf(const Material& m, const Vec3& wi, const Vec3& n, Rng& rng, Vec3& weight) {
  return material_impl::sample_bsdf(m, wi, n, n, rng, weight);
}
