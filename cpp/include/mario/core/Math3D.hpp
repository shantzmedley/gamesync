#pragma once

#include <array>
#include <optional>

#include "mario/core/World.hpp"

namespace mario::core {

// Column-major 4x4 matrix: m[column * 4 + row]. Points are column vectors, so
// (a * b) applies b first. Clip space is right-handed input mapped to Y-up
// NDC with depth in [0, 1].
struct Mat4 {
    std::array<float, 16> m{
        1.0F, 0.0F, 0.0F, 0.0F,
        0.0F, 1.0F, 0.0F, 0.0F,
        0.0F, 0.0F, 1.0F, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F};
};

[[nodiscard]] Mat4 operator*(const Mat4& a, const Mat4& b);
// For a pure rotation matrix this is its inverse.
[[nodiscard]] Mat4 transposed(const Mat4& matrix);

[[nodiscard]] float dot(Vec3 a, Vec3 b);
[[nodiscard]] Vec3 cross(Vec3 a, Vec3 b);
[[nodiscard]] float length(Vec3 value);
// Returns the zero vector for a zero-length input.
[[nodiscard]] Vec3 normalize(Vec3 value);

// Applies the matrix to a point, including the perspective divide.
[[nodiscard]] Vec3 transformPoint(const Mat4& matrix, Vec3 point);
// Applies only the rotation/scale part.
[[nodiscard]] Vec3 transformDirection(const Mat4& matrix, Vec3 direction);

[[nodiscard]] Mat4 translation(Vec3 offset);
[[nodiscard]] Mat4 scaling(Vec3 scale);
// Euler angles in degrees, applied as Y * X * Z.
[[nodiscard]] Mat4 rotationEuler(Vec3 degrees);
[[nodiscard]] Mat4 composeTransform(Vec3 position, Vec3 rotationDegrees, Vec3 scale);

[[nodiscard]] Mat4 orthographic(
    float left, float right, float bottom, float top, float nearPlane, float farPlane);
[[nodiscard]] Mat4 perspective(
    float fovYDegrees, float aspect, float nearPlane, float farPlane);
[[nodiscard]] Mat4 lookAt(Vec3 eye, Vec3 target, Vec3 up);

struct Ray {
    Vec3 origin{};
    Vec3 direction{0.0F, 0.0F, -1.0F};

    [[nodiscard]] Vec3 at(const float distance) const {
        return origin + direction * distance;
    }
};

// Distance along the ray to the horizontal plane y = planeY, if it is hit in
// front of the origin.
[[nodiscard]] std::optional<float> intersectGround(const Ray& ray, float planeY = 0.0F);
// Distance along the ray to an axis-aligned box, if it is hit.
[[nodiscard]] std::optional<float> intersectBox(const Ray& ray, Vec3 minimum, Vec3 maximum);

// Editor camera for a 3D scene: orbits `target` at `distance`. Yaw 0 looks
// toward -Z, so "forward" input moves away from the camera.
struct OrbitCamera {
    Vec3 target{};
    float yawDegrees = 0.0F;
    float pitchDegrees = 35.0F;
    float distance = 600.0F;
};

inline constexpr float CameraFovYDegrees = 50.0F;
inline constexpr float CameraNearPlane = 5.0F;
inline constexpr float CameraFarPlane = 20000.0F;

struct CameraFrame {
    Vec3 eye{};
    Vec3 forward{};
    Vec3 right{};
    Vec3 up{};
};

[[nodiscard]] CameraFrame orbitCameraFrame(const OrbitCamera& camera);
[[nodiscard]] Mat4 orbitViewProjection(const OrbitCamera& camera, float aspect);
// Ray through a viewport position given in NDC (x right, y up, both in [-1, 1]).
[[nodiscard]] Ray orbitPickRay(const OrbitCamera& camera, float aspect, float ndcX, float ndcY);

} // namespace mario::core
