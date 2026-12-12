#pragma once

#include <coil/foundation/geometry.hpp>

#include <array>
#include <optional>

namespace viewport_demo {

/// A point or direction in world space: right-handed, Y up, the ground is the plane y = 0.
struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    friend constexpr bool operator==(Vec3, Vec3) = default;
};

/// A 4x4 matrix in column-major order, as GL's uniformMatrix4fv takes it without transposing.
using Mat4 = std::array<float, 16>;

/// The product a x b.
[[nodiscard]] Mat4 multiply(const Mat4& a, const Mat4& b) noexcept;

/// How far the camera turns per DIP dragged, in radians.
inline constexpr float kOrbitRadiansPerDip = 0.008F;
/// The distance is multiplied by this per wheel step towards the scene.
inline constexpr float kZoomPerStep = 0.85F;
inline constexpr float kMinDistance = 0.05F;
inline constexpr float kMaxDistance = 5000.0F;
/// Pitch stays this far (radians) from straight up or down, so the view never flips.
inline constexpr float kPitchLimit = 1.55F;
/// The vertical field of view, in radians (50 degrees).
inline constexpr float kFieldOfView = 0.8726646F;

/// A camera orbiting `target` on a sphere of radius `distance`. Yaw turns around the world Y axis
/// (0 looks along -Z); pitch is the height angle above the ground (positive looks down at it).
class OrbitCamera {
public:
    OrbitCamera() = default;
    OrbitCamera(Vec3 target, float yaw, float pitch, float distance) noexcept;

    [[nodiscard]] Vec3 target() const noexcept { return m_target; }

    [[nodiscard]] float yaw() const noexcept { return m_yaw; }

    [[nodiscard]] float pitch() const noexcept { return m_pitch; }

    [[nodiscard]] float distance() const noexcept { return m_distance; }

    /// Where the camera is.
    [[nodiscard]] Vec3 eye() const noexcept;

    /// Turns around the target for a drag of (dx, dy) DIPs: right turns the scene with the
    /// pointer, down raises the camera. Pitch is clamped to +-kPitchLimit.
    void orbit(float dx, float dy) noexcept;

    /// Slides camera and target in the view plane for a drag of (dx, dy) DIPs in a view `size`
    /// DIPs big, so a point at the target's depth follows the pointer. Ignored for an empty size.
    void pan(float dx, float dy, coil::foundation::Size size) noexcept;

    /// Zooms by `steps` wheel steps (positive: towards the scene) towards the ground point under
    /// `cursor` (DIPs from the view's top-left corner, the view being `size` DIPs big), so that
    /// point stays under the cursor. Towards the target when the cursor is not over the ground.
    /// The distance stays within [kMinDistance, kMaxDistance].
    void zoomAt(float steps, coil::foundation::Point cursor, coil::foundation::Size size) noexcept;

    /// World to clip space for a view `size` DIPs big (GL clip conventions, depth -1..1).
    [[nodiscard]] Mat4 viewProjection(coil::foundation::Size size) const noexcept;
    /// The inverse of viewProjection(size).
    [[nodiscard]] Mat4 inverseViewProjection(coil::foundation::Size size) const noexcept;

    /// Where `point` appears, in DIPs from the top-left corner of a view `size` DIPs big; nullopt
    /// if it is behind the camera.
    [[nodiscard]] std::optional<coil::foundation::Point>
    project(Vec3 point, coil::foundation::Size size) const noexcept;

    /// The ground point (y = 0) under `cursor`, or nullopt if the ray from the eye misses it.
    [[nodiscard]] std::optional<Vec3> groundAt(coil::foundation::Point cursor,
                                               coil::foundation::Size size) const noexcept;

private:
    struct Basis {
        Vec3 forward;
        Vec3 right;
        Vec3 up;
    };

    [[nodiscard]] Basis basis() const noexcept;
    [[nodiscard]] float nearPlane() const noexcept;
    [[nodiscard]] float farPlane() const noexcept;

    Vec3 m_target{};
    float m_yaw = 0.0F;
    float m_pitch = 0.5F;
    float m_distance = 10.0F;
};

} // namespace viewport_demo
