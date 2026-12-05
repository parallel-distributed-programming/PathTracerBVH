// vec3.h : 3D vector used for points, directions and RGB colors
#pragma once
#include <algorithm>
#include <cmath>

#ifdef __CUDACC__
#define HD __host__ __device__
#else
#define HD
#endif

struct Vec3 {
  double x, y, z;
  HD Vec3() : x(0), y(0), z(0) {}
  HD Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
  HD double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
  HD Vec3& operator+=(const Vec3& b) { x += b.x; y += b.y; z += b.z; return *this; }
  HD Vec3& operator*=(const Vec3& b) { x *= b.x; y *= b.y; z *= b.z; return *this; }
  HD Vec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
};

HD inline Vec3 operator+(const Vec3& a, const Vec3& b) { return Vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
HD inline Vec3 operator-(const Vec3& a, const Vec3& b) { return Vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
HD inline Vec3 operator*(const Vec3& a, const Vec3& b) { return Vec3(a.x * b.x, a.y * b.y, a.z * b.z); }  // component-wise (color)
HD inline Vec3 operator*(const Vec3& a, double s) { return Vec3(a.x * s, a.y * s, a.z * s); }
HD inline Vec3 operator*(double s, const Vec3& a) { return a * s; }
HD inline Vec3 operator/(const Vec3& a, double s) { return a * (1.0 / s); }
HD inline Vec3 operator-(const Vec3& a) { return Vec3(-a.x, -a.y, -a.z); }

HD inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
HD inline Vec3 cross(const Vec3& a, const Vec3& b) {
  return Vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
HD inline double length(const Vec3& a) { return ::sqrt(dot(a, a)); }
HD inline Vec3 normalize(const Vec3& a) { return a / length(a); }
HD inline Vec3 vmin(const Vec3& a, const Vec3& b) {
  return Vec3(b.x < a.x ? b.x : a.x, b.y < a.y ? b.y : a.y, b.z < a.z ? b.z : a.z);
}
HD inline Vec3 vmax(const Vec3& a, const Vec3& b) {
  return Vec3(a.x < b.x ? b.x : a.x, a.y < b.y ? b.y : a.y, a.z < b.z ? b.z : a.z);
}
HD inline double max_component(const Vec3& a) {
  double yz = a.y < a.z ? a.z : a.y;
  return a.x < yz ? yz : a.x;
}
