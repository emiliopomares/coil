#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>

#include <memory>
#include <utility>

namespace coil::core {

// Red stub (SPEC-0048): creates no target and requests no frame.
Expected<std::unique_ptr<UiWindow>> UiWindow::create(UiContext& context,
                                                     platform::WindowSystem& windows,
                                                     render::RenderBackend& renderer,
                                                     platform::WindowId window,
                                                     std::unique_ptr<Widget> root) {
    return std::make_unique<UiWindow>(ConstructionKey{}, context, windows, renderer, window,
                                      render::RenderTargetId{}, render::RenderTargetDesc{},
                                      std::move(root));
}

UiWindow::UiWindow(ConstructionKey /*key*/, UiContext& context, platform::WindowSystem& windows,
                   render::RenderBackend& renderer, platform::WindowId window,
                   render::RenderTargetId target, render::RenderTargetDesc desc,
                   std::unique_ptr<Widget> root)
    : m_context{&context}
    , m_windows{&windows}
    , m_renderer{&renderer}
    , m_window{window}
    , m_target{target}
    , m_desc{desc}
    , m_root{std::move(root)} {}

UiWindow::~UiWindow() {
    m_root.reset();
}

platform::WindowId UiWindow::window() const noexcept {
    return m_window;
}

Widget& UiWindow::root() const noexcept {
    return *m_root;
}

void UiWindow::handleWindowEvent(const platform::WindowEvent& event) {
    static_cast<void>(event);
    static_cast<void>(m_context);
}

Expected<void> UiWindow::renderFrame() {
    static_cast<void>(m_windows);
    static_cast<void>(m_renderer);
    static_cast<void>(m_target);
    static_cast<void>(m_desc);
    return makeUnexpected(ErrorCode::Unavailable, "not implemented");
}

} // namespace coil::core
