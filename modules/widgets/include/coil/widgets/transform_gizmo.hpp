#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace coil::widgets {

/// A point or direction in an application's 3D world.
struct Vector3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;

    friend constexpr bool operator==(Vector3, Vector3) = default;
};

/// What a TransformGizmo's handles do.
enum class GizmoMode : std::uint8_t { Move, Rotate, Scale };

/// One of the world's axes.
enum class GizmoAxis : std::uint8_t { X, Y, Z };

/// A change made by dragging a handle, counted from where the drag began.
struct GizmoEdit {
    GizmoMode mode = GizmoMode::Move;
    /// The axis dragged; nullopt for the middle handle of Scale, which scales on all three.
    std::optional<GizmoAxis> axis;
    /// Move: world units along the axis. Rotate: radians about the axis, counter-clockwise when the
    /// axis points at the viewer (right-handed). Scale: the factor, 1 for none.
    float amount = 0.0F;

    friend constexpr bool operator==(const GizmoEdit&, const GizmoEdit&) = default;
};

/// Steps that amounts keep to while snapping; 0 for none.
struct GizmoSnap {
    float move = 0.0F;   ///< World units.
    float rotate = 0.0F; ///< Radians.
    float scale = 0.0F;  ///< Of the factor, e.g. 0.1.

    friend constexpr bool operator==(GizmoSnap, GizmoSnap) = default;
};

struct GizmoStyle {
    /// The handles' length on screen, and the rings' radius, in DIPs.
    float length = 80.0F;
    float lineWidth = 2.5F;
    /// How near the pointer must be to a handle to take it, in DIPs.
    float reach = 7.0F;
    float headSize = 12.0F;
    std::array<render::Color, 3> axisColors{render::Color::fromRgba8(0xE5, 0x39, 0x35),
                                            render::Color::fromRgba8(0x7C, 0xB3, 0x42),
                                            render::Color::fromRgba8(0x1E, 0x88, 0xE5)};
    /// The middle handle of Scale.
    render::Color allColor = render::Color::fromRgba8(0xD0, 0xD0, 0xD8);
    /// The handle under the pointer or being dragged.
    render::Color activeColor = render::Color::fromRgba8(0xF2, 0xC2, 0x30);
};

/// Handles over a 3D view to move, rotate and scale the thing selected there, in the style of a
/// DCC tool or game editor: three arrows (Move), three rings (Rotate) or three axes ending in boxes
/// with a box in the middle (Scale), in red, green and blue for X, Y and Z, centred on the target.
///
/// It knows nothing of cameras: setProjection gives it where a world point appears (root DIPs), and
/// that is enough to draw the handles at a constant size on screen and to turn a drag into world
/// units. A primary press on a handle starts a drag (onBegin); each move reports the change since
/// the press (onChange); the release ends it (onEnd(true)), and Cancel (Escape) ends it as if
/// nothing had changed (onChange with no change, then onEnd(false)). With snapping on
/// (setSnapping), or while the platform's command key is held at the press, amounts keep to the
/// steps of setSnap. Everything else (presses beside the handles, the wheel) reaches the view under
/// it.
///
/// A press on a handle gives it the focus, so that Escape reaches it; it can take the focus only
/// while it has a target. Lay it over the view (e.g. as a child of the Viewport widget).
/// Automation: role Group named after its mode, with a handle per axis as parts ("x", "y", "z", and
/// "all" for Scale, role Button). UI thread only.
class TransformGizmo final : public core::Widget {
public:
    /// Where a world point appears, in root DIPs; nullopt if it does not (e.g. behind the camera).
    using Projection = std::function<std::optional<foundation::Point>(Vector3)>;

    explicit TransformGizmo(core::UiContext& context, GizmoStyle style = {});

    void setProjection(Projection projection);
    /// Where the handles are centred; nullopt hides them (nothing selected).
    void setTarget(std::optional<Vector3> target);

    [[nodiscard]] std::optional<Vector3> target() const noexcept { return m_target; }

    /// Ends a drag in progress as Cancel does.
    void setMode(GizmoMode mode);

    [[nodiscard]] GizmoMode mode() const noexcept { return m_mode; }

    void setSnap(GizmoSnap snap) { m_snap = snap; }

    void setSnapping(bool snapping) { m_snapping = snapping; }

    [[nodiscard]] bool isSnapping() const noexcept { return m_snapping; }

    void setOnBegin(std::function<void(GizmoMode, std::optional<GizmoAxis>)> onBegin);
    void setOnChange(std::function<void(const GizmoEdit&)> onChange);
    /// Called with whether the change stands (released) or was given up (cancelled).
    void setOnEnd(std::function<void(bool)> onEnd);

    /// The handle under `position` (root DIPs), if any: an axis, or nullopt inside for "all".
    /// Empty optional when there is no handle there.
    [[nodiscard]] std::optional<std::optional<GizmoAxis>>
    handleAt(foundation::Point position) const;

    /// Whether a handle is being dragged.
    [[nodiscard]] bool isDragging() const noexcept { return m_drag.has_value(); }

    /// Where the handle of `axis` (nullopt: Scale's middle one) is grabbed best: the middle of an
    /// arrow or axis, a point on a ring. Nullopt while hidden, or for an axis that points straight
    /// at the viewer.
    [[nodiscard]] std::optional<foundation::Point> grabPoint(std::optional<GizmoAxis> axis) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;
    /// Only over a handle.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;

private:
    /// An axis as the camera shows it now.
    struct ShownAxis {
        GizmoAxis axis;
        /// Where one world unit along the axis goes on screen, from the target (DIPs).
        foundation::Point unit;
        /// The handle's end on screen.
        foundation::Point end;
        /// The ring's points on screen, for Rotate, closed.
        std::vector<foundation::Point> ring;
        /// +1 if the ring runs counter-clockwise on screen for a positive turn, else -1.
        float turn = 1.0F;
    };

    /// A drag of a handle, with the handle as it was at the press: the target moves meanwhile.
    struct Drag {
        std::optional<GizmoAxis> axis;
        foundation::Point from;
        bool snap = false;
        foundation::Point centre;
        foundation::Point unit; ///< ShownAxis::unit of the axis; zero for "all".
        float turn = 1.0F;
        float lastAngle = 0.0F; ///< Of the pointer around the centre, for Rotate.
        float swept = 0.0F;     ///< The angle turned so far, unwrapped.
    };

    /// The target on screen and the axes not seen end on, or nothing while hidden.
    [[nodiscard]] std::optional<foundation::Point> centre() const;
    [[nodiscard]] std::vector<ShownAxis> shownAxes() const;
    /// Where one world unit along each axis goes on screen from `middle`, the target's place.
    [[nodiscard]] std::array<std::optional<foundation::Point>, 3>
    axisUnits(foundation::Point middle, Vector3 target) const;
    /// The ring about axis `index` (0 for X) of world radius `radius`, on screen.
    [[nodiscard]] std::vector<foundation::Point> ringOf(std::size_t index, Vector3 target,
                                                        float radius) const;
    [[nodiscard]] core::Reply onPress(const core::PointerDown& down);
    [[nodiscard]] core::Reply onMove(const core::PointerMove& move);
    [[nodiscard]] GizmoEdit editFor(const Drag& drag, foundation::Point to) const;
    [[nodiscard]] render::Color colorOf(std::optional<GizmoAxis> axis) const;
    void paintAxis(render::Painter& painter, foundation::Point middle,
                   const ShownAxis& shown) const;
    void end(bool stands);

    GizmoStyle m_style;
    Projection m_projection;
    std::optional<Vector3> m_target;
    GizmoMode m_mode = GizmoMode::Move;
    GizmoSnap m_snap{.move = 0.5F, .rotate = 0.2617994F, .scale = 0.1F};
    bool m_snapping = false;
    std::function<void(GizmoMode, std::optional<GizmoAxis>)> m_onBegin;
    std::function<void(const GizmoEdit&)> m_onChange;
    std::function<void(bool)> m_onEnd;
    std::optional<Drag> m_drag;
    /// The handle under the pointer: an axis, or nullopt inside for "all"; empty for none.
    std::optional<std::optional<GizmoAxis>> m_hovered;
};

} // namespace coil::widgets
