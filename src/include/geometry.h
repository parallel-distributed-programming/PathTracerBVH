// geometry.h : rays, primitives, bounding boxes and ray-primitive intersection
#pragma once
#include "vec3.h"
#include <limits>

constexpr double kEps = 1e-6;
constexpr double kInf = std::numeric_limits<double>::infinity();

struct Ray {
  Vec3 o;  // origin
  Vec3 d;  // direction (normalized)
};

struct Hit {
  double t = kInf;  // distance along the ray
  Vec3 p;           // hit position
  Vec3 n;           // shading normal; geometric until Scene interpolates it
  Vec3 gn;          // outward geometric normal for sidedness and ray offsets
  double u = 0.0, v = 0.0;
  int tri_id = -1;
  int material = -1;
  bool is_triangle = false;
};

struct Triangle {
  Vec3 v0, v1, v2;  // counter-clockwise seen from outside
  int material;
};

struct TriangleNormals {
  Vec3 n0, n1, n2;
};

struct Sphere {
  Vec3 center;
  double radius;
  int material;
};

struct AABB {
  Vec3 lo = Vec3(kInf, kInf, kInf);
  Vec3 hi = Vec3(-kInf, -kInf, -kInf);
  HD void expand(const Vec3& p);
  HD void expand(const AABB& b);
  HD Vec3 centroid() const;
  HD double surface_area() const;
  // slab test; returns true if the ray hits the box within (t_min, t_max)
  HD bool intersect(const Ray& r, double t_min, double t_max) const;
  // Reuse inverse directions while traversing multiple boxes for one ray.
  HD bool intersect(const Ray& r, const Vec3& inv_d, double t_min, double t_max) const;
};

HD inline AABB bounds(const Triangle& tri);
HD inline AABB bounds(const Sphere& s);

// Return true and fill `hit` if the primitive is hit closer than hit.t
HD inline bool intersect(const Ray& r, const Triangle& tri, Hit& hit);
HD inline bool intersect(const Ray& r, const Sphere& s, Hit& hit);

HD inline void AABB::expand(const Vec3& p) { lo = vmin(lo, p); hi = vmax(hi, p); }
HD inline void AABB::expand(const AABB& b) { lo = vmin(lo, b.lo); hi = vmax(hi, b.hi); }
HD inline Vec3 AABB::centroid() const { return (lo + hi) * 0.5; }

HD inline double AABB::surface_area() const {
  Vec3 e = hi - lo;
  return 2.0 * (e.x * e.y + e.y * e.z + e.z * e.x);
}

HD inline bool AABB::intersect(const Ray& r, double t_min, double t_max) const {
  return intersect(r, Vec3(1.0 / r.d.x, 1.0 / r.d.y, 1.0 / r.d.z), t_min, t_max);
}

HD inline bool AABB::intersect(const Ray& r, const Vec3& inv_d,
                               double t_min, double t_max) const {
  for (int a = 0; a < 3; a++) {
    double inv = inv_d[a];
    double t0 = (lo[a] - r.o[a]) * inv;
    double t1 = (hi[a] - r.o[a]) * inv;
    if (inv < 0.0) {
      double temp = t0;
      t0 = t1;
      t1 = temp;
    }
    t_min = t0 > t_min ? t0 : t_min;
    t_max = t1 < t_max ? t1 : t_max;
    if (t_max < t_min) return false;
  }
  return true;
}

HD inline AABB bounds(const Triangle& tri) {
  AABB b;
  b.expand(tri.v0);
  b.expand(tri.v1);
  b.expand(tri.v2);
  return b;
}

HD inline AABB bounds(const Sphere& s) {
  Vec3 r(s.radius, s.radius, s.radius);
  AABB b;
  b.lo = s.center - r;
  b.hi = s.center + r;
  return b;
}

// Moller-Trumbore
HD inline bool intersect(const Ray& r, const Triangle& tri, Hit& hit) {
  Vec3 e1 = tri.v1 - tri.v0;
  Vec3 e2 = tri.v2 - tri.v0;
  Vec3 pv = cross(r.d, e2);
  double det = dot(e1, pv);
  if (::fabs(det) < 1e-12) return false;  // ray parallel to the triangle
  double inv_det = 1.0 / det;
  Vec3 tv = r.o - tri.v0;
  double u = dot(tv, pv) * inv_det;
  if (u < 0.0 || u > 1.0) return false;
  Vec3 qv = cross(tv, e1);
  double v = dot(r.d, qv) * inv_det;
  if (v < 0.0 || u + v > 1.0) return false;
  double t = dot(e2, qv) * inv_det;
  if (t <= kEps || t >= hit.t) return false;
  hit.t = t;
  hit.p = r.o + r.d * t;
  hit.gn = normalize(cross(e1, e2));
  hit.n = hit.gn;
  hit.u = u;
  hit.v = v;
  hit.tri_id = -1;  // A traversal supplies the scene index.
  hit.material = tri.material;
  hit.is_triangle = true;
  return true;
}

// solve |o + t d - c|^2 = R^2 (d is normalized)
HD inline bool intersect(const Ray& r, const Sphere& s, Hit& hit) {
  Vec3 oc = r.o - s.center;
  double b = dot(oc, r.d);
  double c = dot(oc, oc) - s.radius * s.radius;
  double disc = b * b - c;
  if (disc < 0.0) return false;
  double sq = ::sqrt(disc);
  double t = -b - sq;
  if (t <= kEps) t = -b + sq;  // origin inside the sphere
  if (t <= kEps || t >= hit.t) return false;
  hit.t = t;
  hit.p = r.o + r.d * t;
  hit.n = (hit.p - s.center) / s.radius;
  hit.gn = hit.n;
  hit.tri_id = -1;
  hit.u = hit.v = 0.0;
  hit.material = s.material;
  hit.is_triangle = false;
  return true;
}
