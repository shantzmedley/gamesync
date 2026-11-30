#include "mario/core/Math3D.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace mario::core {
namespace {

constexpr float DegreesToRadians = 3.14159265358979323846F / 180.0F;

Mat4 rotationAxis(const int axis, const float degrees) {
    const float c = std::cos(degrees * DegreesToRadians);
    const float s = std::sin(degrees * DegreesToRadians);
    Mat4 result;
    if (axis == 0) {
        result.m[5] = c;
        result.m[6] = s;
        result.m[9] = -s;
        result.m[10] = c;
    } else if (axis == 1) {
        result.m[0] = c;
        result.m[2] = -s;
        result.m[8] = s;
        result.m[10] = c;
    } else {
        result.m[0] = c;
        result.m[1] = s;
        result.m[4] = -s;
        result.m[5] = c;
    }
    return result;
}

} // namespace

Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 result;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0F;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[static_cast<std::size_t>(k * 4 + row)] *
                    b.m[static_cast<std::size_t>(column * 4 + k)];
            }
            result.m[static_cast<std::size_t>(column * 4 + row)] = sum;
        }
    }
    return result;
}

Mat4 transposed(const Mat4& matrix) {
    Mat4 result;
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result.m[column * 4 + row] = matrix.m[row * 4 + column];
        }
    }
    return result;
}

float dot(const Vec3 a, const Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 cross(const Vec3 a, const Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float length(const Vec3 value) {
    return std::sqrt(dot(value, value));
}

Vec3 normalize(const Vec3 value) {
    const float size = length(value);
    return size > 0.0F ? value * (1.0F / size) : Vec3{};
}

Vec3 transformPoint(const Mat4& matrix, const Vec3 point) {
    const auto& m = matrix.m;
    const float x = m[0] * point.x + m[4] * point.y + m[8] * point.z + m[12];
    const float y = m[1] * point.x + m[5] * point.y + m[9] * point.z + m[13];
    const float z = m[2] * point.x + m[6] * point.y + m[10] * point.z + m[14];
    const float w = m[3] * point.x + m[7] * point.y + m[11] * point.z + m[15];
    if (w != 0.0F && w != 1.0F) {
        return {x / w, y / w, z / w};
    }
    return {x, y, z};
}

Vec3 transformDirection(const Mat4& matrix, const Vec3 direction) {
    const auto& m = matrix.m;
    return {
        m[0] * direction.x + m[4] * direction.y + m[8] * direction.z,
        m[1] * direction.x + m[5] * direction.y + m[9] * direction.z,
        m[2] * direction.x + m[6] * direction.y + m[10] * direction.z};
}

Mat4 translation(const Vec3 offset) {
    Mat4 result;
    result.m[12] = offset.x;
    result.m[13] = offset.y;
    result.m[14] = offset.z;
    return result;
}

Mat4 scaling(const Vec3 scale) {
    Mat4 result;
    result.m[0] = scale.x;
    result.m[5] = scale.y;
    result.m[10] = scale.z;
    return result;
}

Mat4 rotationEuler(const Vec3 degrees) {
    return rotationAxis(1, degrees.y) * rotationAxis(0, degrees.x) * rotationAxis(2, degrees.z);
}

Mat4 composeTransform(const Vec3 position, const Vec3 rotationDegrees, const Vec3 scale) {
    return translation(position) * rotationEuler(rotationDegrees) * scaling(scale);
}

Mat4 orthographic(
    const float left,
    const float right,
    const float bottom,
    const float top,
    const float nearPlane,
    const float farPlane) {
    Mat4 result;
    result.m[0] = 2.0F / (right - left);
    result.m[5] = 2.0F / (top - bottom);
    result.m[10] = 1.0F / (nearPlane - farPlane);
    result.m[12] = -(right + left) / (right - left);
    result.m[13] = -(top + bottom) / (top - bottom);
    result.m[14] = nearPlane / (nearPlane - farPlane);
    return result;
}

Mat4 perspective(
    const float fovYDegrees,
    const float aspect,
    const float nearPlane,
    const float farPlane) {
    const float f = 1.0F / std::tan(fovYDegrees * DegreesToRadians * 0.5F);
    Mat4 result;
    result.m.fill(0.0F);
    result.m[0] = f / aspect;
    result.m[5] = f;
    result.m[10] = farPlane / (nearPlane - farPlane);
    result.m[11] = -1.0F;
    result.m[14] = nearPlane * farPlane / (nearPlane - farPlane);
    return result;
}

Mat4 lookAt(const Vec3 eye, const Vec3 target, const Vec3 up) {
    const Vec3 f = normalize(target - eye);
    const Vec3 s = normalize(cross(f, up));
    const Vec3 u = cross(s, f);
    Mat4 result;
    result.m = {
        s.x, u.x, -f.x, 0.0F,
        s.y, u.y, -f.y, 0.0F,
        s.z, u.z, -f.z, 0.0F,
        -dot(s, eye), -dot(u, eye), dot(f, eye), 1.0F};
    return result;
}

std::optional<float> intersectGround(const Ray& ray, const float planeY) {
    if (std::abs(ray.direction.y) < 1.0e-6F) {
        return std::nullopt;
    }
    const float distance = (planeY - ray.origin.y) / ray.direction.y;
    return distance >= 0.0F ? std::optional<float>{distance} : std::nullopt;
}

std::optional<float> intersectBox(const Ray& ray, const Vec3 minimum, const Vec3 maximum) {
    float nearest = 0.0F;
    float farthest = std::numeric_limits<float>::max();
    const float origin[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
    const float direction[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
    const float low[3] = {minimum.x, minimum.y, minimum.z};
    const float high[3] = {maximum.x, maximum.y, maximum.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1.0e-6F) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return std::nullopt;
            }
            continue;
        }
        float first = (low[axis] - origin[axis]) / direction[axis];
        float second = (high[axis] - origin[axis]) / direction[axis];
        if (first > second) {
            std::swap(first, second);
        }
        nearest = std::max(nearest, first);
        farthest = std::min(farthest, second);
        if (nearest > farthest) {
            return std::nullopt;
        }
    }
    return nearest;
}

CameraFrame orbitCameraFrame(const OrbitCamera& camera) {
    const float yaw = camera.yawDegrees * DegreesToRadians;
    const float pitch = camera.pitchDegrees * DegreesToRadians;
    const Vec3 offset{
        std::cos(pitch) * std::sin(yaw),
        std::sin(pitch),
        std::cos(pitch) * std::cos(yaw)};
    CameraFrame frame;
    frame.eye = camera.target + offset * camera.distance;
    frame.forward = normalize(camera.target - frame.eye);
    frame.right = normalize(cross(frame.forward, Vec3{0.0F, 1.0F, 0.0F}));
    frame.up = cross(frame.right, frame.forward);
    return frame;
}

Mat4 orbitViewProjection(const OrbitCamera& camera, const float aspect) {
    const auto frame = orbitCameraFrame(camera);
    return perspective(CameraFovYDegrees, aspect, CameraNearPlane, CameraFarPlane) *
        lookAt(frame.eye, camera.target, frame.up);
}

Ray orbitPickRay(
    const OrbitCamera& camera,
    const float aspect,
    const float ndcX,
    const float ndcY) {
    const auto frame = orbitCameraFrame(camera);
    const float halfHeight = std::tan(CameraFovYDegrees * DegreesToRadians * 0.5F);
    return {
        frame.eye,
        normalize(
            frame.forward +
            frame.right * (ndcX * halfHeight * aspect) +
            frame.up * (ndcY * halfHeight))};
}

} // namespace mario::core
