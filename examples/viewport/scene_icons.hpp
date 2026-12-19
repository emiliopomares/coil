#pragma once

#include "orbit_camera.hpp"
#include "scene_outline.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/widgets/tree_view.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace viewport_demo {

/// The radius of an icon's disc, in DIPs; presses within it pick the icon.
inline constexpr float kSceneIconRadius = 12.0F;

/// The line drawing of `kind`'s icon centred on `centre`, to stroke: a sun for lights, a camera, a
/// cube for meshes, a speaker for audio, a small grid for grids; nothing for groups.
[[nodiscard]] coil::render::Path iconShape(SceneKind kind, coil::foundation::Point centre);

/// Icons over a 3D view, in the style of a DCC tool's object overlays: one per placed object of the
/// scene (placedObjects), drawn where `camera` shows its position. Each icon is a dark disc ringed
/// and drawn in its kind's colour, with a dashed stem down to the ground under it; the selected one
/// has a thicker accent ring. Farther icons are drawn first, so nearer ones cover them; objects
/// behind the camera have none. Lies over the view (e.g. as a child of the Viewport widget) and
/// takes only the points over its icons, so everything else (orbit, pan, zoom) reaches the view.
/// A primary press on an icon selects its object alone, nearest first; with the platform's command
/// modifier it adds the object to the selection or takes it out. The pointer over an icon shows a
/// pointing hand. Every selected object's icon is ringed. setShown(false) hides every icon. While
/// the app draws out a selection rectangle (setMarquee) it is shown over the icons, a translucent
/// accent fill with an accent border. Automation: role Group, named "Scene icons",
/// hidden while hidden, with an icon per object in view ("icon#<object id>", role Button, named
/// after its object, selected with it, offering "press"), nearest first.
class SceneIcons final : public coil::core::Widget {
public:
    /// Icons for `scene`'s placed objects, as `camera` sees them. Borrows `scene`, which must
    /// outlive the widget and may change between calls; `camera` is asked at every paint and press.
    SceneIcons(coil::core::UiContext& context, const std::vector<SceneObject>& scene,
               std::function<OrbitCamera()> camera);

    /// Highlights the icons of `ids` (empty: none); does not call onSelect.
    void setSelection(std::vector<coil::widgets::TreeItemId> ids);

    /// The selected objects, sorted.
    [[nodiscard]] const std::vector<coil::widgets::TreeItemId>& selection() const noexcept {
        return m_selection;
    }

    [[nodiscard]] bool isSelected(coil::widgets::TreeItemId id) const;

    /// Shows the rectangle being drawn out (root DIPs), or none.
    void setMarquee(std::optional<coil::foundation::Rect> marquee);

    [[nodiscard]] std::optional<coil::foundation::Rect> marquee() const noexcept {
        return m_marquee;
    }

    /// The objects whose icons are centred inside `area` (root DIPs), nearest first; none while
    /// hidden.
    [[nodiscard]] std::vector<coil::widgets::TreeItemId> iconsIn(coil::foundation::Rect area) const;

    /// Shows or hides every icon; hidden, it draws nothing and takes no point.
    void setShown(bool shown);

    [[nodiscard]] bool isShown() const noexcept { return m_shown; }

    /// The user pressed an icon: its object's id, and whether the press added it to the selection
    /// or took it out (command modifier) rather than selecting it alone. selection() is already
    /// changed. Called inside the widget's event handling.
    void setOnSelect(std::function<void(coil::widgets::TreeItemId, bool toggled)> onSelect);

    /// Where `id`'s icon is centred (root DIPs), or nullopt if it has none: unplaced, behind the
    /// camera, or hidden.
    [[nodiscard]] std::optional<coil::foundation::Point>
    iconCentre(coil::widgets::TreeItemId id) const;

    /// The object whose icon is under `position`, nearest first.
    [[nodiscard]] std::optional<coil::widgets::TreeItemId>
    iconAt(coil::foundation::Point position) const;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<coil::platform::CursorShape>
    cursor(coil::foundation::Point position) const override;

protected:
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;
    [[nodiscard]] std::vector<coil::core::AutomationPart> automationParts() const override;
    /// Only over an icon.
    [[nodiscard]] bool hitTest(coil::foundation::Point position) const override;

private:
    /// A placed object as the camera sees it now.
    struct Shown {
        const SceneObject* object;
        coil::foundation::Point centre;                ///< Root DIPs.
        std::optional<coil::foundation::Point> ground; ///< Under it on y = 0, if it is above.
        float distance;                                ///< From the eye.
    };

    /// The icons in view, farthest first.
    [[nodiscard]] std::vector<Shown> shown() const;
    void setHovered(std::optional<coil::widgets::TreeItemId> id);

    const std::vector<SceneObject>* m_scene;
    std::function<OrbitCamera()> m_camera;
    std::function<void(coil::widgets::TreeItemId, bool)> m_onSelect;
    std::vector<coil::widgets::TreeItemId> m_selection; ///< Sorted.
    std::optional<coil::foundation::Rect> m_marquee;
    std::optional<coil::widgets::TreeItemId> m_hovered;
    bool m_shown = true;
};

} // namespace viewport_demo
