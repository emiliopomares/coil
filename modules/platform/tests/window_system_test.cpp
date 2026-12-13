#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace coil::platform {

namespace {

/// The smallest WindowSystem: overrides only what the port requires, so every call with a default
/// reaches the base class.
class MinimalWindowSystem final : public WindowSystem {
public:
    [[nodiscard]] Expected<WindowId> createWindow(const WindowDesc& /*desc*/) override {
        return WindowId{.value = 1};
    }

    [[nodiscard]] Expected<void> destroyWindow(WindowId /*id*/) override { return {}; }

    [[nodiscard]] std::vector<WindowId> windows() const override { return {WindowId{.value = 1}}; }

    [[nodiscard]] Expected<std::string> title(WindowId /*id*/) const override { return ""; }

    [[nodiscard]] Expected<void> setTitle(WindowId /*id*/, std::string_view /*title*/) override {
        return {};
    }

    [[nodiscard]] Expected<WindowSize> size(WindowId /*id*/) const override {
        return WindowSize{.width = 1, .height = 1};
    }

    [[nodiscard]] Expected<void> setSize(WindowId /*id*/, WindowSize /*size*/) override {
        return {};
    }

    [[nodiscard]] Expected<bool> resizable(WindowId /*id*/) const override { return false; }

    [[nodiscard]] Expected<WindowSizeLimits> sizeLimits(WindowId /*id*/) const override {
        return WindowSizeLimits{};
    }

    [[nodiscard]] Expected<void> setSizeLimits(WindowId /*id*/,
                                               WindowSizeLimits /*limits*/) override {
        return {};
    }

    [[nodiscard]] Expected<WindowSize> pixelSize(WindowId /*id*/) const override {
        return WindowSize{.width = 1, .height = 1};
    }

    [[nodiscard]] Expected<float> displayScale(WindowId /*id*/) const override { return 1.0F; }

    [[nodiscard]] Expected<void> presentImage(WindowId /*id*/, const Image& /*image*/) override {
        return {};
    }

    [[nodiscard]] std::vector<WindowEvent> pollEvents() override { return {}; }

    [[nodiscard]] std::vector<WindowEvent> waitEvents(Clock::Duration /*timeout*/) override {
        return {};
    }
};

TEST(WindowSystem, PO0_PositionsAreUnavailableByDefault) {
    MinimalWindowSystem system;
    const WindowId id{.value = 1};

    const Expected<ScreenPoint> position = system.position(id);
    const Expected<void> moved = system.setPosition(id, ScreenPoint{.x = 3, .y = 4});

    ASSERT_FALSE(position.has_value());
    EXPECT_EQ(position.error().code(), ErrorCode::Unavailable);
    ASSERT_FALSE(moved.has_value());
    EXPECT_EQ(moved.error().code(), ErrorCode::Unavailable);
}

} // namespace

} // namespace coil::platform
