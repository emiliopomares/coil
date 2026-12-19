#include <coil/automation/automation_service.hpp>
#include <coil/core/automation.hpp>
#include <coil/core/command_router.hpp>
#include <coil/core/property_store.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::automation {

namespace {

/// What covers a widget hidden from screenshots.
constexpr Pixel kMask{.r = 0x80, .g = 0x80, .b = 0x80, .a = 0xFF};

Point middleOf(Rect rect) {
    return {.x = rect.left() + (rect.size.width / 2.0F),
            .y = rect.top() + (rect.size.height / 2.0F)};
}

/// Whether `point` lies in `rect`, edges included.
bool inside(Rect rect, Point point) {
    return point.x >= rect.left() && point.x <= rect.right() && point.y >= rect.top() &&
           point.y <= rect.bottom();
}

/// Fills `rect` (pixels) of `image` with kMask, cut to the image.
void mask(Image& image, Rect rect) {
    const auto clampTo = [](float value, std::uint32_t most) {
        return static_cast<std::uint32_t>(std::clamp(value, 0.0F, static_cast<float>(most)));
    };
    const std::uint32_t left = clampTo(std::floor(rect.left()), image.width());
    const std::uint32_t right = clampTo(std::ceil(rect.right()), image.width());
    const std::uint32_t top = clampTo(std::floor(rect.top()), image.height());
    const std::uint32_t bottom = clampTo(std::ceil(rect.bottom()), image.height());
    const std::span<Pixel> pixels = image.pixels();
    for (std::uint32_t y = top; y < bottom; ++y) {
        const auto row = std::next(pixels.begin(), static_cast<std::ptrdiff_t>(y) *
                                                       static_cast<std::ptrdiff_t>(image.width()));
        std::fill(std::next(row, left), std::next(row, right), kMask);
    }
}

/// Where `node` is drawn and hit: a widget's content, inside what its modifiers add around it, or
/// a part's own rectangle.
Rect shownBounds(const core::AutomationNode& node, const core::UiContext& context) {
    const core::Widget* widget = node.part ? nullptr : context.resolve(node.widget);
    return widget != nullptr ? widget->contentBounds() : node.bounds;
}

/// Masks in `image` every node of `node`'s tree that must not be seen, `scale` pixels per DIP.
void maskHidden(Image& image, const core::AutomationNode& node, const core::UiContext& context,
                float scale) {
    const core::Widget* widget = context.resolve(node.widget);
    if (node.info.state.sensitive ||
        (!node.part && widget != nullptr && widget->isScreenshotHidden())) {
        const Rect shown = shownBounds(node, context);
        mask(image, Rect{.origin = {.x = shown.left() * scale, .y = shown.top() * scale},
                         .size = {.width = shown.size.width * scale,
                                  .height = shown.size.height * scale}});
        return;
    }
    for (const core::AutomationNode& child : node.children) {
        maskHidden(image, child, context, scale);
    }
}

/// Gives every node of `node`'s tree the bounds its widget draws in.
void showBounds(core::AutomationNode& node, const core::UiContext& context) {
    node.bounds = shownBounds(node, context);
    for (core::AutomationNode& child : node.children) {
        showBounds(child, context);
    }
}

} // namespace

std::optional<core::AutomationNode> findIn(const core::AutomationNode& root, std::string_view id) {
    if (root.id.value() == id) {
        return root;
    }
    for (const core::AutomationNode& child : root.children) {
        if (std::optional<core::AutomationNode> found = findIn(child, id)) {
            return found;
        }
    }
    return std::nullopt;
}

Expected<void> AutomationService::addWindow(core::UiWindow& window, std::string name,
                                            InputSink sink) {
    if (name.empty() || std::ranges::contains(m_windows, name, &Entry::name)) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("the window name \"{}\" is empty or taken", name));
    }
    if (!sink) {
        sink = m_sink;
    }
    if (!sink) {
        sink = [&window](const platform::RawInputEvent& event) { window.handleInput(event); };
    }
    m_windows.push_back({.name = std::move(name), .window = &window, .sink = std::move(sink)});
    return {};
}

void AutomationService::removeWindow(const core::UiWindow* window) {
    std::erase_if(m_windows, [window](const Entry& entry) { return entry.window == window; });
}

std::vector<WindowEntry> AutomationService::windows() const {
    std::vector<WindowEntry> all;
    all.reserve(m_windows.size());
    for (const Entry& entry : m_windows) {
        all.push_back({.name = entry.name,
                       .window = entry.window->window(),
                       .bounds = entry.window->root().bounds()});
    }
    return all;
}

Expected<const AutomationService::Entry*>
AutomationService::entryNamed(std::string_view name) const {
    if (name.empty() && !m_windows.empty()) {
        return &m_windows.front();
    }
    const auto found = std::ranges::find(m_windows, name, &Entry::name);
    if (found == m_windows.end()) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no window named \"{}\"", name));
    }
    return &*found;
}

Expected<core::AutomationNode> AutomationService::snapshot(std::string_view window) const {
    const Expected<const Entry*> named = entryNamed(window);
    if (!named) {
        return std::unexpected{named.error()};
    }
    const core::Widget& root = (*named)->window->root();
    core::AutomationNode tree = root.automationSnapshot();
    showBounds(tree, root.context());
    return tree;
}

Expected<core::AutomationNode> AutomationService::find(std::string_view id,
                                                       std::string_view window) const {
    Expected<core::AutomationNode> tree = snapshot(window);
    if (!tree) {
        return tree;
    }
    std::optional<core::AutomationNode> found = findIn(*tree, id);
    if (!found) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no widget with id \"{}\"", id));
    }
    return std::move(*found);
}

void AutomationService::click(const Entry& entry, Point at, platform::PointerButton button,
                              platform::KeyModifiers modifiers, std::uint32_t clicks) {
    const platform::WindowId id = entry.window->window();
    entry.sink(platform::PointerMoved{.window = id, .pointer = kVirtualPointer, .position = at});
    for (std::uint32_t count = 1; count <= clicks; ++count) {
        entry.sink(platform::PointerPressed{.window = id,
                                            .pointer = kVirtualPointer,
                                            .button = button,
                                            .position = at,
                                            .modifiers = modifiers,
                                            .clicks = count});
        entry.sink(platform::PointerReleased{
            .window = id, .pointer = kVirtualPointer, .button = button, .position = at});
    }
}

Expected<void> AutomationService::perform(std::string_view id, const Action& action,
                                          std::string_view window) {
    const Expected<const Entry*> named = entryNamed(window);
    if (!named) {
        return std::unexpected{named.error()};
    }
    const Entry& entry = **named;
    core::UiWindow& ui = *entry.window;
    const Expected<core::AutomationNode> node = find(id, window);
    if (!node) {
        return std::unexpected{node.error()};
    }
    if (!node->info.state.enabled || node->info.state.hidden) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("\"{}\" is disabled or hidden", id));
    }
    const platform::WindowId target = ui.window();
    const Rect shown = shownBounds(*node, ui.root().context());
    if (action.at && !inside(shown, *action.at)) {
        return makeUnexpected(
            ErrorCode::InvalidArgument,
            std::format("({}, {}) is outside \"{}\"", action.at->x, action.at->y, id));
    }
    const Point middle = action.at.value_or(middleOf(shown));
    const auto focus = [&ui, &node, id] -> Expected<void> {
        if (const Expected<void> focused = ui.router().setFocus(node->widget); !focused) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  std::format("\"{}\" cannot take the focus", id));
        }
        return {};
    };
    switch (action.kind) {
    case ActionKind::Click:
        click(entry, middle, platform::PointerButton::Primary, action.modifiers, 1);
        return {};
    case ActionKind::DoubleClick:
        click(entry, middle, platform::PointerButton::Primary, action.modifiers, 2);
        return {};
    case ActionKind::RightClick:
        click(entry, middle, platform::PointerButton::Secondary, action.modifiers, 1);
        return {};
    case ActionKind::Focus:
        return focus();
    case ActionKind::Type:
        if (Expected<void> focused = focus(); !focused) {
            return focused;
        }
        entry.sink(platform::TextEntered{.window = target, .text = action.text});
        return {};
    case ActionKind::Key:
        if (Expected<void> focused = focus(); !focused) {
            return focused;
        }
        entry.sink(platform::KeyPressed{
            .window = target, .key = action.key, .modifiers = action.modifiers, .repeat = false});
        entry.sink(platform::KeyReleased{
            .window = target, .key = action.key, .modifiers = action.modifiers});
        return {};
    case ActionKind::Scroll:
        entry.sink(platform::PointerScrolled{.window = target,
                                             .pointer = kVirtualPointer,
                                             .position = middle,
                                             .deltaX = action.deltaX,
                                             .deltaY = action.deltaY});
        return {};
    case ActionKind::Hover:
        entry.sink(platform::PointerMoved{
            .window = target, .pointer = kVirtualPointer, .position = middle});
        return {};
    case ActionKind::DragTo: {
        entry.sink(platform::PointerMoved{
            .window = target, .pointer = kVirtualPointer, .position = middle});
        entry.sink(platform::PointerPressed{.window = target,
                                            .pointer = kVirtualPointer,
                                            .button = action.button,
                                            .position = middle,
                                            .modifiers = action.modifiers});
        // On the way, so that the move counts as a drag however short it is.
        constexpr int kSteps = 4;
        for (int step = 1; step <= kSteps; ++step) {
            const float share = static_cast<float>(step) / static_cast<float>(kSteps);
            entry.sink(
                platform::PointerMoved{.window = target,
                                       .pointer = kVirtualPointer,
                                       .position = {.x = std::lerp(middle.x, action.to.x, share),
                                                    .y = std::lerp(middle.y, action.to.y, share)}});
        }
        entry.sink(platform::PointerReleased{.window = target,
                                             .pointer = kVirtualPointer,
                                             .button = action.button,
                                             .position = action.to});
        return {};
    }
    }
    return makeUnexpected(ErrorCode::InvalidArgument, "unknown action");
}

void AutomationService::offerCommands(core::CommandRouter& commands,
                                      core::PropertyStore& properties,
                                      std::set<std::string, std::less<>> allowed) {
    m_commands = &commands;
    m_properties = &properties;
    m_allowed = std::move(allowed);
}

void AutomationService::withdrawCommands() noexcept {
    m_commands = nullptr;
    m_properties = nullptr;
    m_allowed.clear();
}

Expected<Image> AutomationService::screenshot(std::string_view window) {
    const Expected<const Entry*> named = entryNamed(window);
    if (!named) {
        return std::unexpected{named.error()};
    }
    core::UiWindow& ui = *(*named)->window;
    Expected<Image> image = ui.captureFrame();
    if (!image) {
        return image;
    }
    const float width = ui.root().bounds().size.width;
    const float scale = width > 0.0F ? static_cast<float>(image->width()) / width : 1.0F;
    maskHidden(*image, ui.root().automationSnapshot(), ui.root().context(), scale);
    return image;
}

} // namespace coil::automation
