#include "orbit_camera.hpp"

#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Size;

constexpr std::size_t kDimension = 4;

[[nodiscard]] Vec3 operator+(Vec3 a, Vec3 b) noexcept {
    return {.x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z};
}

[[nodiscard]] Vec3 operator-(Vec3 a, Vec3 b) noexcept {
    return {.x = a.x - b.x, .y = a.y - b.y, .z = a.z - b.z};
}

[[nodiscard]] Vec3 operator*(Vec3 v, float s) noexcept {
    return {.x = v.x * s, .y = v.y * s, .z = v.z * s};
}

[[nodiscard]] float dot(Vec3 a, Vec3 b) noexcept {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
}

[[nodiscard]] Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {.x = (a.y * b.z) - (a.z * b.y),
            .y = (a.z * b.x) - (a.x * b.z),
            .z = (a.x * b.y) - (a.y * b.x)};
}

[[nodiscard]] Vec3 normalized(Vec3 v) noexcept {
    const float length = std::sqrt(dot(v, v));
    return length > 0.0F ? v * (1.0F / length) : v;
}

/// The element at `row`, `col` of a column-major matrix.
[[nodiscard]] float element(const Mat4& m, std::size_t row, std::size_t col) noexcept {
    return *std::next(m.cbegin(), static_cast<std::ptrdiff_t>((col * kDimension) + row));
}

[[nodiscard]] bool isUsable(Size size) noexcept {
    return std::isfinite(size.width) && std::isfinite(size.height) && size.width > 0.0F &&
           size.height > 0.0F;
}

[[nodiscard]] float aspectOf(Size size) noexcept {
    return isUsable(size) ? size.width / size.height : 1.0F;
}

/// The cursor in normalized device coordinates (x right, y up, -1..1 across the view).
[[nodiscard]] Point toNdc(Point cursor, Size size) noexcept {
    return {.x = ((2.0F * cursor.x) / size.width) - 1.0F,
            .y = 1.0F - ((2.0F * cursor.y) / size.height)};
}

} // namespace

Mat4 multiply(const Mat4& a, const Mat4& b) noexcept {
    Mat4 product{};
    for (std::size_t col = 0; col < kDimension; ++col) {
        for (std::size_t row = 0; row < kDimension; ++row) {
            float sum = 0.0F;
            for (std::size_t k = 0; k < kDimension; ++k) {
                sum += element(a, row, k) * element(b, k, col);
            }
            *std::next(product.begin(), static_cast<std::ptrdiff_t>((col * kDimension) + row)) =
                sum;
        }
    }
    return product;
}

OrbitCamera::OrbitCamera(Vec3 target, float yaw, float pitch, float distance) noexcept
    : m_target{target}
    , m_yaw{yaw}
    , m_pitch{std::clamp(pitch, -kPitchLimit, kPitchLimit)}
    , m_distance{std::clamp(distance, kMinDistance, kMaxDistance)} {}

Vec3 OrbitCamera::eye() const noexcept {
    const Vec3 away{.x = std::cos(m_pitch) * std::sin(m_yaw),
                    .y = std::sin(m_pitch),
                    .z = std::cos(m_pitch) * std::cos(m_yaw)};
    return m_target + (away * m_distance);
}

OrbitCamera::Basis OrbitCamera::basis() const noexcept {
    const Vec3 forward = normalized(m_target - eye());
    const Vec3 right = normalized(cross(forward, Vec3{.x = 0.0F, .y = 1.0F, .z = 0.0F}));
    return {.forward = forward, .right = right, .up = cross(right, forward)};
}

float OrbitCamera::nearPlane() const noexcept {
    return std::max(0.005F, m_distance * 0.01F);
}

float OrbitCamera::farPlane() const noexcept {
    return std::max(1000.0F, m_distance * 200.0F);
}

void OrbitCamera::orbit(float dx, float dy) noexcept {
    if (!std::isfinite(dx) || !std::isfinite(dy)) {
        return;
    }
    m_yaw -= dx * kOrbitRadiansPerDip;
    m_pitch = std::clamp(m_pitch + (dy * kOrbitRadiansPerDip), -kPitchLimit, kPitchLimit);
}

void OrbitCamera::pan(float dx, float dy, Size size) noexcept {
    if (!isUsable(size) || !std::isfinite(dx) || !std::isfinite(dy)) {
        return;
    }
    const float worldPerDip = 2.0F * m_distance * std::tan(kFieldOfView / 2.0F) / size.height;
    const Basis axes = basis();
    m_target = m_target + (axes.right * (-dx * worldPerDip)) + (axes.up * (dy * worldPerDip));
}

void OrbitCamera::zoomAt(float steps, Point cursor, Size size) noexcept {
    if (!std::isfinite(steps)) {
        return;
    }
    const float distance =
        std::clamp(m_distance * std::pow(kZoomPerStep, steps), kMinDistance, kMaxDistance);
    const float factor = distance / m_distance;
    const Vec3 anchor = groundAt(cursor, size).value_or(m_target);
    m_target = anchor + ((m_target - anchor) * factor);
    m_distance = distance;
}

Mat4 OrbitCamera::viewProjection(Size size) const noexcept {
    const Basis axes = basis();
    const Vec3 from = eye();
    const Mat4 view{axes.right.x,           axes.up.x,           -axes.forward.x,         0.0F,
                    axes.right.y,           axes.up.y,           -axes.forward.y,         0.0F,
                    axes.right.z,           axes.up.z,           -axes.forward.z,         0.0F,
                    -dot(axes.right, from), -dot(axes.up, from), dot(axes.forward, from), 1.0F};
    const float focal = 1.0F / std::tan(kFieldOfView / 2.0F);
    const float nearZ = nearPlane();
    const float farZ = farPlane();
    const Mat4 projection{focal / aspectOf(size),
                          0.0F,
                          0.0F,
                          0.0F,
                          0.0F,
                          focal,
                          0.0F,
                          0.0F,
                          0.0F,
                          0.0F,
                          (farZ + nearZ) / (nearZ - farZ),
                          -1.0F,
                          0.0F,
                          0.0F,
                          (2.0F * farZ * nearZ) / (nearZ - farZ),
                          0.0F};
    return multiply(projection, view);
}

Mat4 OrbitCamera::inverseViewProjection(Size size) const noexcept {
    const Basis axes = basis();
    const Vec3 from = eye();
    const Mat4 inverseView{axes.right.x,    axes.right.y,    axes.right.z,    0.0F,
                           axes.up.x,       axes.up.y,       axes.up.z,       0.0F,
                           -axes.forward.x, -axes.forward.y, -axes.forward.z, 0.0F,
                           from.x,          from.y,          from.z,          1.0F};
    const float focal = 1.0F / std::tan(kFieldOfView / 2.0F);
    const float nearZ = nearPlane();
    const float farZ = farPlane();
    const Mat4 inverseProjection{aspectOf(size) / focal,
                                 0.0F,
                                 0.0F,
                                 0.0F,
                                 0.0F,
                                 1.0F / focal,
                                 0.0F,
                                 0.0F,
                                 0.0F,
                                 0.0F,
                                 0.0F,
                                 (nearZ - farZ) / (2.0F * farZ * nearZ),
                                 0.0F,
                                 0.0F,
                                 -1.0F,
                                 (farZ + nearZ) / (2.0F * farZ * nearZ)};
    return multiply(inverseView, inverseProjection);
}

std::optional<Point> OrbitCamera::project(Vec3 point, Size size) const noexcept {
    if (!isUsable(size)) {
        return std::nullopt;
    }
    const Mat4 transform = viewProjection(size);
    const auto clip = [&transform, point](std::size_t row) {
        return (element(transform, row, 0) * point.x) + (element(transform, row, 1) * point.y) +
               (element(transform, row, 2) * point.z) + element(transform, row, 3);
    };
    const float w = clip(3);
    if (w <= 0.0F) {
        return std::nullopt;
    }
    const float ndcX = clip(0) / w;
    const float ndcY = clip(1) / w;
    return Point{.x = (ndcX + 1.0F) * 0.5F * size.width, .y = (1.0F - ndcY) * 0.5F * size.height};
}

std::optional<Vec3> OrbitCamera::groundAt(Point cursor, Size size) const noexcept {
    if (!isUsable(size) || !std::isfinite(cursor.x) || !std::isfinite(cursor.y)) {
        return std::nullopt;
    }
    const Point ndc = toNdc(cursor, size);
    const float halfHeight = std::tan(kFieldOfView / 2.0F);
    const Basis axes = basis();
    const Vec3 direction = axes.forward + (axes.right * (ndc.x * halfHeight * aspectOf(size))) +
                           (axes.up * (ndc.y * halfHeight));
    const Vec3 from = eye();
    if (direction.y == 0.0F) {
        return std::nullopt;
    }
    const float along = -from.y / direction.y;
    if (along <= 0.0F || along * std::sqrt(dot(direction, direction)) > farPlane()) {
        return std::nullopt;
    }
    return from + (direction * along);
}

} // namespace viewport_demo
