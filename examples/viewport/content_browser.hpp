#pragma once

#include "content_icons.hpp"
#include "content_model.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/scroll_view.hpp>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace viewport_demo {

/// Runs work after the current input batch, when the widget tree may change: a widget must not
/// destroy itself (or an ancestor) while it is handling an intent.
using Defer = std::function<void(std::function<void()>)>;

/// Receives an error that happened inside event handling, where it cannot be returned (the app
/// reports it and ends).
using ReportError = std::function<void(const coil::Error&)>;

class FolderPane;

/// A context-menu request on a content card.
struct CardMenuRequest {
    ContentFile file;
    coil::platform::WindowId window;  ///< The window the card is in.
    coil::foundation::Point position; ///< In that window's root coordinates.
};

/// Card and pane metrics, in DIPs.
inline constexpr float kCardWidth = 112.0F;
inline constexpr float kCardHeight = 140.0F;
inline constexpr float kCardHeader = 22.0F;
inline constexpr float kCardIcon = 72.0F;
inline constexpr float kCardGap = 12.0F;
inline constexpr float kFolderRow = 24.0F;
/// How far the pointer moves with a card held before the card is dragged.
inline constexpr float kDragThreshold = 4.0F;
/// How far one wheel step scrolls the cards.
inline constexpr float kScrollStep = 40.0F;

/// The header colours: red for textures, yellow for FBX files.
inline constexpr coil::render::Color kTextureHeader = coil::render::Color::fromHex(0xC62828FFU);
inline constexpr coil::render::Color kFbxHeader = coil::render::Color::fromHex(0xF2C230FFU);

/// The card shown under the pointer while a content file is dragged, and the drop target's
/// highlight while the pointer is over it. Never takes pointer input itself. Put it above the other
/// widgets.
class DragGhost final : public coil::core::Widget {
public:
    /// `dropTarget` gives the rectangle drops are accepted in (window DIPs), if any.
    [[nodiscard]] static coil::foundation::Expected<std::unique_ptr<DragGhost>>
    create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           coil::render::FontId font, const ContentIcons& icons,
           std::function<std::optional<coil::foundation::Rect>()> dropTarget,
           ReportError reportError);

    DragGhost(coil::core::UiContext& context, const ContentIcons& icons,
              std::function<std::optional<coil::foundation::Rect>()> dropTarget,
              ReportError reportError, std::unique_ptr<coil::widgets::Label> name);

    /// Shows `file` dragged with the pointer at `position`.
    void move(const ContentFile& file, coil::foundation::Point position);
    /// Hides the ghost.
    void end();

    [[nodiscard]] const std::optional<ContentFile>& dragged() const noexcept { return m_file; }

    /// Whether the pointer is over the drop target.
    [[nodiscard]] bool overTarget() const;

protected:
    /// Never: points go through to the widgets under the ghost.
    [[nodiscard]] bool hitTest(coil::foundation::Point position) const override;
    void arrangeContent(coil::foundation::Rect contentBounds) override;
    void paint(coil::render::Painter& painter) const override;

private:
    [[nodiscard]] coil::foundation::Rect ghostRect() const;

    const ContentIcons* m_icons;
    std::function<std::optional<coil::foundation::Rect>()> m_dropTarget;
    ReportError m_reportError;
    coil::widgets::Label* m_name; ///< Owned as a child.
    std::optional<ContentFile> m_file;
    coil::foundation::Point m_position{};
};

/// The content browser: a folder pane (the way to the
/// current folder, each part clicked to go there, its parent as "../" unless at the root,
/// then its subfolders, each clicked to go there) beside a scrolling grid of cards, one per image
/// or FBX file of the folder: a red "Texture" or yellow "FBX" header, the kind's icon and the file
/// name. A card dragged and released over the drop target calls onDrop with the file and the
/// release position; a context-menu request on a card calls onCardMenu. UI thread only.
class ContentBrowser {
public:
    /// Builds the panes for `navigator`'s current folder. Fails as Label::create does.
    /// `icons`, `ghost` and `shaper` must outlive the browser.
    [[nodiscard]] static coil::foundation::Expected<std::unique_ptr<ContentBrowser>>
    create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           coil::render::FontId font, ContentNavigator navigator, const ContentIcons& icons,
           DragGhost& ghost, Defer defer, ReportError reportError,
           std::function<void(const ContentFile&, coil::foundation::Point)> onDrop);

    ContentBrowser(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                   coil::render::FontId font, ContentNavigator navigator, const ContentIcons& icons,
                   DragGhost& ghost, Defer defer, ReportError reportError,
                   std::function<void(const ContentFile&, coil::foundation::Point)> onDrop);

    ContentBrowser(const ContentBrowser&) = delete;
    ContentBrowser& operator=(const ContentBrowser&) = delete;
    ContentBrowser(ContentBrowser&&) = delete;
    ContentBrowser& operator=(ContentBrowser&&) = delete;
    ~ContentBrowser() = default;

    /// The folder pane and the card grid, once each: the caller puts them in the tree (e.g. either
    /// side of a splitter). Precondition: not taken before.
    [[nodiscard]] std::unique_ptr<coil::core::Widget> takeFolderPane();
    [[nodiscard]] std::unique_ptr<coil::core::Widget> takeCardGrid();

    [[nodiscard]] const ContentNavigator& navigator() const noexcept { return m_navigator; }

    /// Goes into the subfolder at `index` of the current listing, or to the parent, now, rebuilding
    /// the panes; if the folder cannot be read the folder pane's heading shows why and the browser
    /// stays where it was. Not from inside the panes' event handling: their clicks defer these.
    void enter(std::size_t index);
    void up();
    /// Goes `levels` folders up, as up() does.
    void climb(std::size_t levels);

    /// Called with the new location (ContentNavigator::location()) each time enter() or up() moves
    /// to another folder. Replaces any earlier callback.
    void setOnFolderChanged(std::function<void(const std::string&)> onFolderChanged);
    /// Called for a context-menu request on a card, inside the card's event handling (it must not
    /// destroy the card: defer that). Without one, requests go on to the grid's ancestors.
    /// Replaces any earlier callback.
    void setOnCardMenu(std::function<void(const CardMenuRequest&)> onCardMenu);

private:
    /// Rebuilds both panes for the current folder; heading shows `problem` if given.
    [[nodiscard]] coil::foundation::Expected<void> show(const std::string* problem);
    [[nodiscard]] coil::foundation::Expected<void> addHeading(const std::string* problem);
    void showOrReport(coil::foundation::Expected<void> moved);

    coil::core::UiContext* m_context;
    const coil::render::TextShaper* m_shaper;
    coil::render::FontId m_font;
    ContentNavigator m_navigator;
    const ContentIcons* m_icons;
    DragGhost* m_ghost;
    Defer m_defer;
    ReportError m_reportError;
    std::function<void(const ContentFile&, coil::foundation::Point)> m_onDrop;
    std::function<void(const std::string&)> m_onFolderChanged;
    std::function<void(const CardMenuRequest&)> m_onCardMenu;
    std::unique_ptr<coil::core::Widget> m_folderPaneOwned;
    std::unique_ptr<coil::core::Widget> m_cardGridOwned;
    FolderPane* m_folderPane = nullptr;                ///< Owned by the tree once taken.
    coil::widgets::WrapPanel* m_cardGrid = nullptr;    ///< Owned by the tree once taken.
    coil::widgets::ScrollView* m_cardScroll = nullptr; ///< Around m_cardGrid.
};

} // namespace viewport_demo
