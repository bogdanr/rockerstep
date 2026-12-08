// 3-vectors and 3x3 matrices (double precision) for sky and mount geometry.
#pragma once
#include <cmath>

namespace dob {

struct Vec3 {
  double x = 0, y = 0, z = 0;
  constexpr Vec3() = default;
  constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
  Vec3 operator-() const { return {-x, -y, -z}; }
  Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
  double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
  Vec3 cross(const Vec3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
  double norm() const { return std::sqrt(x * x + y * y + z * z); }
  Vec3 normalized() const {
    double n = norm();
    return n > 0 ? Vec3{x / n, y / n, z / n} : Vec3{0, 0, 1};
  }
};

// Unit vector from a longitude-like angle `lon` (measured from +x toward +y) and latitude-like `lat`.
inline Vec3 vecFromAngles(double lon, double lat) {
  double cl = std::cos(lat);
  return {cl * std::cos(lon), cl * std::sin(lon), std::sin(lat)};
}

// Inverse of vecFromAngles. lon in (-pi, pi], lat in [-pi/2, pi/2].
inline void anglesFromVec(const Vec3& v, double& lon, double& lat) {
  double r = std::sqrt(v.x * v.x + v.y * v.y);
  lon = (r == 0) ? 0.0 : std::atan2(v.y, v.x);
  lat = std::atan2(v.z, r);
}

// Angular separation between two unit vectors, robust for small angles.
inline double angleBetween(const Vec3& a, const Vec3& b) {
  return std::atan2(a.cross(b).norm(), a.dot(b));
}

struct Mat3 {
  double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  static Mat3 identity() { return Mat3{}; }
  static Mat3 zero() {
    Mat3 r;
    for (auto& row : r.m)
      for (double& v : row) v = 0;
    return r;
  }
  Vec3 operator*(const Vec3& v) const {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
  }
  Mat3 operator*(const Mat3& o) const {
    Mat3 r = zero();
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) {
        double s = 0;
        for (int k = 0; k < 3; k++) s += m[i][k] * o.m[k][j];
        r.m[i][j] = s;
      }
    return r;
  }
  Mat3 transposed() const {
    Mat3 r;
    for (int i = 0; i < 3; i++)
      for (int j = 0; j < 3; j++) r.m[i][j] = m[j][i];
    return r;
  }
  double det() const {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  }
};

// Active rotations (rotate a vector by +angle about the axis, right-handed).
inline Mat3 rotX(double a) {
  Mat3 r;
  double c = std::cos(a), s = std::sin(a);
  r.m[1][1] = c; r.m[1][2] = -s;
  r.m[2][1] = s; r.m[2][2] = c;
  return r;
}
inline Mat3 rotY(double a) {
  Mat3 r;
  double c = std::cos(a), s = std::sin(a);
  r.m[0][0] = c; r.m[0][2] = s;
  r.m[2][0] = -s; r.m[2][2] = c;
  return r;
}
inline Mat3 rotZ(double a) {
  Mat3 r;
  double c = std::cos(a), s = std::sin(a);
  r.m[0][0] = c; r.m[0][1] = -s;
  r.m[1][0] = s; r.m[1][1] = c;
  return r;
}

// Rotation about unit axis `k` by angle |w| where w = axis * angle (Rodrigues).
inline Mat3 rotFromVector(const Vec3& w) {
  double th = w.norm();
  if (th < 1e-15) return Mat3::identity();
  Vec3 k = w * (1.0 / th);
  double c = std::cos(th), s = std::sin(th), t = 1 - c;
  Mat3 r;
  r.m[0][0] = t * k.x * k.x + c;       r.m[0][1] = t * k.x * k.y - s * k.z; r.m[0][2] = t * k.x * k.z + s * k.y;
  r.m[1][0] = t * k.x * k.y + s * k.z; r.m[1][1] = t * k.y * k.y + c;       r.m[1][2] = t * k.y * k.z - s * k.x;
  r.m[2][0] = t * k.x * k.z - s * k.y; r.m[2][1] = t * k.y * k.z + s * k.x; r.m[2][2] = t * k.z * k.z + c;
  return r;
}

// Re-orthonormalises a nearly-orthogonal rotation matrix (Gram-Schmidt on rows).
inline Mat3 orthonormalize(const Mat3& a) {
  Vec3 r0{a.m[0][0], a.m[0][1], a.m[0][2]};
  Vec3 r1{a.m[1][0], a.m[1][1], a.m[1][2]};
  r0 = r0.normalized();
  r1 = (r1 - r0 * r0.dot(r1)).normalized();
  Vec3 r2 = r0.cross(r1);
  Mat3 r;
  r.m[0][0] = r0.x; r.m[0][1] = r0.y; r.m[0][2] = r0.z;
  r.m[1][0] = r1.x; r.m[1][1] = r1.y; r.m[1][2] = r1.z;
  r.m[2][0] = r2.x; r.m[2][1] = r2.y; r.m[2][2] = r2.z;
  return r;
}

}  // namespace dob
