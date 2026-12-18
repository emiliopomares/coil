#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/input_source_contract.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform/window_system_contract.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_pen.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::platform::WindowDesc;
using coil::platform::WindowId;
using coil::platform_sdl3::createSdlWindowSystem;
using coil::platform_sdl3::sdlWindowId;
using coil::platform_sdl3::SdlWindowSystemOptions;

/// Headless options: SDL's dummy video driver needs no display and no graphics library.
SdlWindowSystemOptions headless() {
    return {.videoDriver = "dummy"};
}

TEST(SdlWindowSystem, AC1_CreatesWithHeadlessDriver) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    ASSERT_NE(*system, nullptr);
    EXPECT_NE(SDL_WasInit(SDL_INIT_VIDEO), 0U);
    EXPECT_TRUE((*system)->windows().empty());
}

TEST(SdlWindowSystem, AC3_UnknownDriverIsUnavailable) {
    const auto system = createSdlWindowSystem({.videoDriver = "no-such-driver"});
    ASSERT_FALSE(system.has_value());
    EXPECT_EQ(system.error().code(), ErrorCode::Unavailable);
    EXPECT_FALSE(system.error().message().empty());
    EXPECT_EQ(SDL_WasInit(SDL_INIT_VIDEO), 0U);
}

TEST(SdlWindowSystem, AC4_SecondInstanceIsUnavailableUntilFirstIsDestroyed) {
    auto first = createSdlWindowSystem(headless());
    ASSERT_TRUE(first.has_value()) << std::format("{}", first.error());

    const auto second = createSdlWindowSystem(headless());
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().code(), ErrorCode::Unavailable);

    first->reset();
    const auto third = createSdlWindowSystem(headless());
    EXPECT_TRUE(third.has_value());
}

TEST(SdlWindowSystem, AC5_DestructionClosesWindowsAndShutsDownVideo) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    ASSERT_TRUE(
        (*system)->createWindow(WindowDesc{.title = "A", .size = {.width = 64, .height = 64}}));
    ASSERT_TRUE(
        (*system)->createWindow(WindowDesc{.title = "B", .size = {.width = 64, .height = 64}}));
    EXPECT_EQ((*system)->windows().size(), 2U);
    EXPECT_NE(SDL_WasInit(SDL_INIT_VIDEO), 0U);

    system->reset();
    EXPECT_EQ(SDL_WasInit(SDL_INIT_VIDEO), 0U);
}

TEST(SdlWindowSystem, AC7_SdlWindowIdMatchesSdl) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id =
        (*system)->createWindow(WindowDesc{.title = "A", .size = {.width = 64, .height = 64}});
    ASSERT_TRUE(id.has_value());

    const auto sdlId = sdlWindowId(**system, *id);
    ASSERT_TRUE(sdlId.has_value()) << std::format("{}", sdlId.error());
    EXPECT_NE(*sdlId, 0U);
    SDL_Window* window = SDL_GetWindowFromID(*sdlId);
    ASSERT_NE(window, nullptr);
    EXPECT_STREQ(SDL_GetWindowTitle(window), "A");

    const auto unknown = sdlWindowId(**system, WindowId{.value = 999});
    ASSERT_FALSE(unknown.has_value());
    EXPECT_EQ(unknown.error().code(), ErrorCode::NotFound);

    const coil::platform::testing::FakeWindowSystem fake;
    const auto notSdl = sdlWindowId(fake, WindowId{.value = 1});
    ASSERT_FALSE(notSdl.has_value());
    EXPECT_EQ(notSdl.error().code(), ErrorCode::InvalidArgument);
}

} // namespace

namespace coil::platform {
namespace {

/// Tag naming the SDL3 adapter in the contract suite (the implementation class is private).
struct Sdl3 {};

} // namespace

template <>
struct WindowSystemContractTraits<Sdl3> {
    static std::unique_ptr<WindowSystem> make() {
        auto system = platform_sdl3::createSdlWindowSystem(headless());
        if (!system.has_value()) {
            ADD_FAILURE() << std::format("cannot create SDL window system: {}", system.error());
            std::abort();
        }
        return std::move(*system);
    }

    /// Simulates the OS: pushes a real SDL close-request event for the window.
    static void requestClose(WindowSystem& system, WindowId id) {
        const auto sdlId = platform_sdl3::sdlWindowId(system, id);
        ASSERT_TRUE(succeeds(sdlId));
        SDL_Event event{};
        event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
        event.window.windowID = *sdlId;
        ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
    }

    /// Simulates a resize from outside the port: resizes the SDL window directly. SDL then reports
    /// it as SDL_EVENT_WINDOW_RESIZED, as it does when the user drags an edge.
    static void userResize(WindowSystem& system, WindowId id, WindowSize size) {
        const auto sdlId = platform_sdl3::sdlWindowId(system, id);
        ASSERT_TRUE(succeeds(sdlId));
        SDL_Window* window = SDL_GetWindowFromID(*sdlId);
        ASSERT_NE(window, nullptr) << SDL_GetError();
        ASSERT_TRUE(SDL_SetWindowSize(window, size.width, size.height)) << SDL_GetError();
    }

    /// Reads the SDL window surface back, pixel by pixel.
    static Expected<Image> framebuffer(const WindowSystem& system, WindowId id) {
        const auto sdlId = platform_sdl3::sdlWindowId(system, id);
        if (!sdlId.has_value()) {
            return std::unexpected(sdlId.error());
        }
        SDL_Surface* surface = SDL_GetWindowSurface(SDL_GetWindowFromID(*sdlId));
        if (surface == nullptr) {
            return makeUnexpected(ErrorCode::Internal,
                                  std::format("no window surface: {}", SDL_GetError()));
        }
        Image image{static_cast<std::uint32_t>(surface->w), static_cast<std::uint32_t>(surface->h)};
        auto it = image.pixels().begin();
        for (int y = 0; y < surface->h; ++y) {
            for (int x = 0; x < surface->w; ++x) {
                Pixel& pixel = *it++;
                if (!SDL_ReadSurfacePixel(surface, x, y, &pixel.r, &pixel.g, &pixel.b, &pixel.a)) {
                    return makeUnexpected(ErrorCode::Internal,
                                          std::format("cannot read pixel: {}", SDL_GetError()));
                }
            }
        }
        return image;
    }
};

using Sdl3Implementations = ::testing::Types<Sdl3>;
INSTANTIATE_TYPED_TEST_SUITE_P(Sdl3, WindowSystemContract, Sdl3Implementations);

namespace {

/// SDL's window id for `id`, or 0 (and a test failure).
SDL_WindowID sdlIdOf(const WindowSystem& system, WindowId id) {
    const auto sdlId = platform_sdl3::sdlWindowId(system, id);
    EXPECT_TRUE(succeeds(sdlId));
    return sdlId.value_or(0);
}

/// SDL's button number for a role.
Uint8 sdlButton(PointerButton button) {
    switch (button) {
    case PointerButton::Primary:
        return SDL_BUTTON_LEFT;
    case PointerButton::Secondary:
        return SDL_BUTTON_RIGHT;
    case PointerButton::Middle:
        return SDL_BUTTON_MIDDLE;
    case PointerButton::Back:
        return SDL_BUTTON_X1;
    case PointerButton::Forward:
        return SDL_BUTTON_X2;
    }
    return 0;
}

constexpr SDL_MouseID kSdlMouse = 1;

void push(SDL_Event event) {
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

void pushButton(SDL_WindowID window, Uint8 button, bool down, Point position, Uint8 clicks = 1) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.windowID = window;
    event.button.which = kSdlMouse;
    event.button.button = button;
    event.button.down = down;
    event.button.clicks = clicks;
    event.button.x = position.x;
    event.button.y = position.y;
    push(event);
}

void pushWheel(SDL_WindowID window, Point position, float dx, float dy,
               SDL_MouseWheelDirection direction) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.windowID = window;
    event.wheel.which = kSdlMouse;
    event.wheel.x = dx;
    event.wheel.y = dy;
    event.wheel.direction = direction;
    event.wheel.mouse_x = position.x;
    event.wheel.mouse_y = position.y;
    push(event);
}

/// One SDL drop event: BEGIN and COMPLETE carry no file, FILE carries `file` dropped at `position`.
void pushDrop(SDL_EventType type, SDL_WindowID window, Point position, const char* file = nullptr) {
    SDL_Event event{};
    event.type = type;
    event.drop.windowID = window;
    event.drop.x = position.x;
    event.drop.y = position.y;
    event.drop.data = file;
    push(event);
}

void pushMotion(SDL_WindowID window, Point position) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.windowID = window;
    event.motion.which = kSdlMouse;
    event.motion.x = position.x;
    event.motion.y = position.y;
    push(event);
}

/// Every Key and the SDL keycode that produces it (SPEC-0027 AC-5), written out from the spec.
constexpr std::array<std::pair<SDL_Keycode, Key>, 67> kKeyTable{{
    {SDLK_A, Key::A},
    {SDLK_B, Key::B},
    {SDLK_C, Key::C},
    {SDLK_D, Key::D},
    {SDLK_E, Key::E},
    {SDLK_F, Key::F},
    {SDLK_G, Key::G},
    {SDLK_H, Key::H},
    {SDLK_I, Key::I},
    {SDLK_J, Key::J},
    {SDLK_K, Key::K},
    {SDLK_L, Key::L},
    {SDLK_M, Key::M},
    {SDLK_N, Key::N},
    {SDLK_O, Key::O},
    {SDLK_P, Key::P},
    {SDLK_Q, Key::Q},
    {SDLK_R, Key::R},
    {SDLK_S, Key::S},
    {SDLK_T, Key::T},
    {SDLK_U, Key::U},
    {SDLK_V, Key::V},
    {SDLK_W, Key::W},
    {SDLK_X, Key::X},
    {SDLK_Y, Key::Y},
    {SDLK_Z, Key::Z},
    {SDLK_0, Key::Digit0},
    {SDLK_1, Key::Digit1},
    {SDLK_2, Key::Digit2},
    {SDLK_3, Key::Digit3},
    {SDLK_4, Key::Digit4},
    {SDLK_5, Key::Digit5},
    {SDLK_6, Key::Digit6},
    {SDLK_7, Key::Digit7},
    {SDLK_8, Key::Digit8},
    {SDLK_9, Key::Digit9},
    {SDLK_F1, Key::F1},
    {SDLK_F2, Key::F2},
    {SDLK_F3, Key::F3},
    {SDLK_F4, Key::F4},
    {SDLK_F5, Key::F5},
    {SDLK_F6, Key::F6},
    {SDLK_F7, Key::F7},
    {SDLK_F8, Key::F8},
    {SDLK_F9, Key::F9},
    {SDLK_F10, Key::F10},
    {SDLK_F11, Key::F11},
    {SDLK_F12, Key::F12},
    {SDLK_RETURN, Key::Enter},
    {SDLK_ESCAPE, Key::Escape},
    {SDLK_BACKSPACE, Key::Backspace},
    {SDLK_TAB, Key::Tab},
    {SDLK_SPACE, Key::Space},
    {SDLK_LEFT, Key::Left},
    {SDLK_RIGHT, Key::Right},
    {SDLK_UP, Key::Up},
    {SDLK_DOWN, Key::Down},
    {SDLK_HOME, Key::Home},
    {SDLK_END, Key::End},
    {SDLK_PAGEUP, Key::PageUp},
    {SDLK_PAGEDOWN, Key::PageDown},
    {SDLK_INSERT, Key::Insert},
    {SDLK_DELETE, Key::Delete},
    {SDLK_LSHIFT, Key::Shift},
    {SDLK_LCTRL, Key::Control},
    {SDLK_LALT, Key::Alt},
    {SDLK_LGUI, Key::Super},
}};

SDL_Keycode sdlKeyOf(Key key) {
    for (const auto& [sdl, coil] : kKeyTable) {
        if (coil == key) {
            return sdl;
        }
    }
    ADD_FAILURE() << "no SDL keycode for key " << static_cast<int>(key);
    return SDLK_UNKNOWN;
}

void pushKey(SDL_WindowID window, SDL_Keycode key, SDL_Keymod mod, bool down, bool repeat) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = window;
    event.key.key = key;
    event.key.mod = mod;
    event.key.down = down;
    event.key.repeat = repeat;
    push(event);
}

void pushText(SDL_WindowID window, const char* utf8) {
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = window;
    event.text.text = utf8;
    push(event);
}

} // namespace

/// Pushes real SDL mouse events, as SDL would for a device.
template <>
struct InputSourceContractTraits<Sdl3> {
    static std::unique_ptr<WindowSystem> make() { return WindowSystemContractTraits<Sdl3>::make(); }

    static InputSource& input(WindowSystem& system) {
        auto source = platform_sdl3::inputSourceOf(system);
        if (!source.has_value()) {
            ADD_FAILURE() << std::format("no input source: {}", source.error());
            std::abort();
        }
        return source->get();
    }

    static void move(WindowSystem& system, WindowId id, Point position) {
        pushMotion(sdlIdOf(system, id), position);
    }

    static void press(WindowSystem& system, WindowId id, PointerButton button, Point position) {
        pushButton(sdlIdOf(system, id), sdlButton(button), true, position);
    }

    static void release(WindowSystem& system, WindowId id, PointerButton button, Point position) {
        pushButton(sdlIdOf(system, id), sdlButton(button), false, position);
    }

    static void scroll(WindowSystem& system, WindowId id, Point position, float dx, float dy) {
        pushWheel(sdlIdOf(system, id), position, dx, dy, SDL_MOUSEWHEEL_NORMAL);
    }

    static void requestClose(WindowSystem& system, WindowId id) {
        WindowSystemContractTraits<Sdl3>::requestClose(system, id);
    }

    static void key(WindowSystem& system, WindowId id, Key key, KeyModifiers modifiers, bool down,
                    bool repeat) {
        SDL_Keymod mod = SDL_KMOD_NONE;
        mod |= modifiers.shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
        mod |= modifiers.control ? SDL_KMOD_LCTRL : SDL_KMOD_NONE;
        mod |= modifiers.alt ? SDL_KMOD_LALT : SDL_KMOD_NONE;
        mod |= modifiers.super ? SDL_KMOD_LGUI : SDL_KMOD_NONE;
        pushKey(sdlIdOf(system, id), sdlKeyOf(key), mod, down, repeat);
    }

    static void text(WindowSystem& system, WindowId id, const char* utf8) {
        pushText(sdlIdOf(system, id), utf8);
    }
};

INSTANTIATE_TYPED_TEST_SUITE_P(Sdl3, InputSourceContract, Sdl3Implementations);

namespace {

/// Pushes a display-scale-changed event for an SDL window, as SDL would on a display change.
void pushScaleChanged(SDL_WindowID sdlId) {
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED;
    event.window.windowID = sdlId;
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

TEST(SdlWindowSystem, SD1_DummyDriverHasScaleOne) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const WindowSize size{.width = 100, .height = 80};
    const auto id = (*system)->createWindow({.title = "A", .size = size});
    ASSERT_TRUE(succeeds(id));
    EXPECT_EQ((*system)->displayScale(*id), 1.0F);
    EXPECT_EQ((*system)->pixelSize(*id), size);
}

TEST(SdlWindowSystem, SD3_WindowsUseHighPixelDensity) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto fixed =
        (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    const auto resizable = (*system)->createWindow(
        {.title = "B", .size = {.width = 100, .height = 80}, .resizable = true});
    for (const auto& id : {fixed, resizable}) {
        ASSERT_TRUE(succeeds(id));
        const auto sdlId = sdlWindowId(**system, *id);
        ASSERT_TRUE(succeeds(sdlId));
        SDL_Window* window = SDL_GetWindowFromID(*sdlId);
        ASSERT_NE(window, nullptr) << SDL_GetError();
        EXPECT_NE(SDL_GetWindowFlags(window) & SDL_WINDOW_HIGH_PIXEL_DENSITY, 0U);
    }
}

TEST(SdlWindowSystem, SD2_UnchangedScaleEventsAreDropped) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto sdlId = sdlWindowId(**system, *id);
    ASSERT_TRUE(succeeds(sdlId));

    SDL_Window* foreign = SDL_CreateWindow("Foreign", 64, 64, 0);
    ASSERT_NE(foreign, nullptr) << SDL_GetError();
    pushScaleChanged(*sdlId);
    pushScaleChanged(*sdlId);
    pushScaleChanged(SDL_GetWindowID(foreign));

    // The dummy driver's scale stays 1.0: an "unchanged" scale is not a change (rule 4).
    EXPECT_EQ((*system)->pollEvents(), std::vector<WindowEvent>{});
    SDL_DestroyWindow(foreign);
}

TEST(SdlInputSource, SI1_SdlSpecifics) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    const SDL_WindowID window = sdlIdOf(**system, *id);
    const Point at{.x = 3.0F, .y = 4.0F};

    pushWheel(window, at, 0.5F, 1.0F, SDL_MOUSEWHEEL_FLIPPED);
    pushButton(window, SDL_BUTTON_X2 + 1, true, at);
    SDL_Window* foreign = SDL_CreateWindow("Foreign", 64, 64, 0);
    ASSERT_NE(foreign, nullptr) << SDL_GetError();
    pushMotion(SDL_GetWindowID(foreign), at);
    EXPECT_EQ(withoutTimeOrDevice(source->get().pollInput()),
              (std::vector<RawInputEvent>{PointerScrolled{
                  .window = *id, .position = at, .deltaX = -0.5F, .deltaY = -1.0F}}));
    SDL_DestroyWindow(foreign);

    testing::FakeWindowSystem fake;
    EXPECT_TRUE(failsWith(platform_sdl3::inputSourceOf(fake), ErrorCode::InvalidArgument));
}

TEST(SdlInputSource, SI2_PressesCarryHeldModifiers) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    const SDL_WindowID window = sdlIdOf(**system, *id);
    const Point at{.x = 3.0F, .y = 4.0F};

    SDL_SetModState(SDL_KMOD_LSHIFT | SDL_KMOD_RCTRL);
    pushButton(window, SDL_BUTTON_LEFT, true, at);
    const std::vector<RawInputEvent> shifted = withoutTimeOrDevice(source->get().pollInput());
    SDL_SetModState(SDL_KMOD_NONE);
    pushButton(window, SDL_BUTTON_LEFT, true, at);
    const std::vector<RawInputEvent> plain = withoutTimeOrDevice(source->get().pollInput());

    const std::vector<RawInputEvent> expectedShifted{
        PointerPressed{.window = *id,
                       .button = PointerButton::Primary,
                       .position = at,
                       .modifiers = {.shift = true, .control = true}}};
    EXPECT_EQ(shifted, expectedShifted);
    const std::vector<RawInputEvent> expectedPlain{
        PointerPressed{.window = *id, .button = PointerButton::Primary, .position = at}};
    EXPECT_EQ(plain, expectedPlain);

    // The second press of a double click; a device that does not count still pressed once.
    pushButton(window, SDL_BUTTON_LEFT, true, at, 2);
    pushButton(window, SDL_BUTTON_LEFT, true, at, 0);
    const std::vector<RawInputEvent> expectedDouble{
        PointerPressed{
            .window = *id, .button = PointerButton::Primary, .position = at, .clicks = 2},
        PointerPressed{.window = *id, .button = PointerButton::Primary, .position = at}};
    EXPECT_EQ(withoutTimeOrDevice(source->get().pollInput()), expectedDouble);
}

TEST(SdlInputSource, FilesDroppedTogetherAreOneEventAtTheComplete) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    const SDL_WindowID window = sdlIdOf(**system, *id);
    const Point at{.x = 30.0F, .y = 40.0F};

    pushDrop(SDL_EVENT_DROP_BEGIN, window, {});
    pushDrop(SDL_EVENT_DROP_FILE, window, at, "/photos/one.png");
    EXPECT_EQ(source->get().pollInput(), std::vector<RawInputEvent>{}) << "not complete yet";
    pushDrop(SDL_EVENT_DROP_FILE, window, at, "/photos/two words.png");
    pushDrop(SDL_EVENT_DROP_FILE, window, at, ""); // not a file
    pushDrop(SDL_EVENT_DROP_COMPLETE, window, at);
    EXPECT_EQ(withoutTimeOrDevice(source->get().pollInput()),
              (std::vector<RawInputEvent>{
                  FilesDropped{.window = *id,
                               .position = at,
                               .paths = {"/photos/one.png", "/photos/two words.png"}}}));

    // A drop of no files (e.g. text dragged in) is no event; neither is one on a foreign window.
    pushDrop(SDL_EVENT_DROP_BEGIN, window, {});
    pushDrop(SDL_EVENT_DROP_COMPLETE, window, at);
    // A drop that begins again before completing forgets the files it had so far.
    pushDrop(SDL_EVENT_DROP_FILE, window, at, "/photos/abandoned.png");
    pushDrop(SDL_EVENT_DROP_BEGIN, window, {});
    pushDrop(SDL_EVENT_DROP_COMPLETE, window, at);
    SDL_Window* foreign = SDL_CreateWindow("Foreign", 64, 64, 0);
    ASSERT_NE(foreign, nullptr) << SDL_GetError();
    pushDrop(SDL_EVENT_DROP_BEGIN, SDL_GetWindowID(foreign), {});
    pushDrop(SDL_EVENT_DROP_FILE, SDL_GetWindowID(foreign), at, "/elsewhere.png");
    pushDrop(SDL_EVENT_DROP_COMPLETE, SDL_GetWindowID(foreign), at);
    EXPECT_EQ(source->get().pollInput(), std::vector<RawInputEvent>{});
    SDL_DestroyWindow(foreign);
}

// SPEC-0027: SDL keyboard specifics (SK<n>).

TEST(SdlInputSource, SK1_KeyTable) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    const SDL_WindowID window = sdlIdOf(**system, *id);

    std::vector<RawInputEvent> expected;
    for (const auto& [sdl, key] : kKeyTable) {
        pushKey(window, sdl, SDL_KMOD_NONE, true, false);
        expected.emplace_back(KeyPressed{.window = *id, .key = key});
    }
    // Right-hand modifiers count as the same keys (Q3).
    for (const auto& [sdl, key] :
         {std::pair{SDLK_RSHIFT, Key::Shift}, std::pair{SDLK_RCTRL, Key::Control},
          std::pair{SDLK_RALT, Key::Alt}, std::pair{SDLK_RGUI, Key::Super}}) {
        pushKey(window, sdl, SDL_KMOD_NONE, true, false);
        expected.emplace_back(KeyPressed{.window = *id, .key = key});
    }
    pushKey(window, SDLK_VOLUMEUP, SDL_KMOD_NONE, true, false); // not in the enum: dropped
    pushKey(0, SDLK_A, SDL_KMOD_NONE, true, false);             // no focused window: dropped
    pushText(window, "");                                       // empty text: dropped
    EXPECT_EQ(withoutTimeOrDevice(source->get().pollInput()), expected);
}

TEST(SdlInputSource, SK2_TextInputIsStarted) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    SDL_Window* window = SDL_GetWindowFromID(sdlIdOf(**system, *id));
    ASSERT_NE(window, nullptr) << SDL_GetError();
    EXPECT_TRUE(SDL_TextInputActive(window));
}

TEST(SdlInputSource, CompositionCountsInBytes) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    EXPECT_STREQ(SDL_GetHint(SDL_HINT_IME_IMPLEMENTED_UI), "composition");

    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_EDITING;
    event.edit.windowID = sdlIdOf(**system, *id);
    event.edit.text = "a\u65E5\u672C\u8A9E"; // a, then three characters of three bytes
    event.edit.start = 2;                    // after the first of those
    event.edit.length = 1;
    push(event);
    event.edit.text = "";
    event.edit.start = -1;
    event.edit.length = -1;
    push(event);
    EXPECT_EQ(
        withoutTimeOrDevice(source->get().pollInput()),
        (std::vector<RawInputEvent>{
            TextComposing{.window = *id, .text = "a\u65E5\u672C\u8A9E", .cursor = 4, .selected = 3},
            TextComposing{.window = *id, .text = "", .cursor = 0, .selected = 0}}));
}

TEST(SdlInputSource, FingersPensAndGamepadsComeAsThemselves) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    const auto source = platform_sdl3::inputSourceOf(**system);
    ASSERT_TRUE(succeeds(source));
    const SDL_WindowID window = sdlIdOf(**system, *id);
    using coil::platform::PointerKind;

    SDL_Event finger{};
    finger.type = SDL_EVENT_FINGER_DOWN;
    finger.tfinger.windowID = window;
    finger.tfinger.fingerID = 3;
    finger.tfinger.x = 0.5F; // from 0 to 1 across the window
    finger.tfinger.y = 0.25F;
    finger.tfinger.pressure = 1.0F;
    push(finger);
    finger.type = SDL_EVENT_FINGER_UP;
    push(finger);
    SDL_Event madeUp{}; // the mouse SDL would make from that finger
    madeUp.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    madeUp.button.windowID = window;
    madeUp.button.which = std::numeric_limits<SDL_MouseID>::max();
    madeUp.button.button = SDL_BUTTON_LEFT;
    madeUp.button.down = true;
    push(madeUp);

    SDL_Event pen{};
    pen.type = SDL_EVENT_PEN_AXIS;
    pen.paxis.windowID = window;
    pen.paxis.which = 9;
    pen.paxis.axis = SDL_PEN_AXIS_PRESSURE;
    pen.paxis.value = 0.5F;
    pen.paxis.x = 10.0F;
    pen.paxis.y = 20.0F;
    push(pen);
    pen = {};
    pen.type = SDL_EVENT_PEN_DOWN;
    pen.ptouch.windowID = window;
    pen.ptouch.which = 9;
    pen.ptouch.x = 10.0F;
    pen.ptouch.y = 20.0F;
    pen.ptouch.down = true;
    push(pen);

    SDL_Event pad{};
    pad.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    pad.gbutton.which = 7;
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    pad.gbutton.down = true;
    push(pad);

    const Point at{.x = 50.0F, .y = 20.0F};
    const Point penAt{.x = 10.0F, .y = 20.0F};
    EXPECT_EQ(withoutTimeOrDevice(source->get().pollInput()),
              (std::vector<RawInputEvent>{
                  PointerPressed{
                      .window = *id, .position = at, .kind = PointerKind::Touch, .pressure = 1.0F},
                  PointerReleased{.window = *id, .position = at, .kind = PointerKind::Touch},
                  PointerMoved{
                      .window = *id, .position = penAt, .kind = PointerKind::Pen, .pressure = 0.5F},
                  PointerPressed{
                      .window = *id, .position = penAt, .kind = PointerKind::Pen, .pressure = 0.5F},
                  coil::platform::GamepadPressed{.window = *id,
                                                 .gamepad = {.value = 7},
                                                 .button = coil::platform::GamepadButton::South},
              }))
        << "the made-up mouse press is left out; the gamepad's goes to the only window";
}

TEST(SdlWindowSystem, HeadlessDriversHaveNoPopups) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto parent =
        (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(parent));
    const auto code = [&system](const WindowDesc& desc) -> std::optional<ErrorCode> {
        const auto made = (*system)->createWindow(desc);
        if (made) {
            return std::nullopt;
        }
        return made.error().code();
    };
    const coil::platform::PopupPlacement placement{
        .parent = *parent, .x = 0, .y = 0, .kind = coil::platform::PopupKind::Menu};
    EXPECT_EQ(code({.size = {.width = 10, .height = 10}, .popup = placement}),
              ErrorCode::Unavailable);
    EXPECT_EQ(code({.size = {.width = 10, .height = 10}, .resizable = true, .popup = placement}),
              ErrorCode::InvalidArgument);
    coil::platform::PopupPlacement orphan = placement;
    orphan.parent = WindowId{.value = 99};
    EXPECT_EQ(code({.size = {.width = 10, .height = 10}, .popup = orphan}), ErrorCode::NotFound);
}

TEST(SdlWindowSystem, TellsSdlWhereTextIsTyped) {
    auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value()) << std::format("{}", system.error());
    const auto id = (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(id));
    EXPECT_TRUE(succeeds((*system)->setTextInputArea(
        *id, Rect{.origin = {.x = 10.4F, .y = 20.0F}, .size = {.width = 1.5F, .height = 18.0F}})));
    SDL_Rect area{};
    int cursor = -1;
    ASSERT_TRUE(SDL_GetTextInputArea(SDL_GetWindowFromID(sdlIdOf(**system, *id)), &area, &cursor));
    EXPECT_EQ(area.x, 10);
    EXPECT_EQ(area.y, 20);
    EXPECT_EQ(area.w, 2);
    EXPECT_EQ(area.h, 18);
    EXPECT_EQ(cursor, 0);
    EXPECT_TRUE(succeeds((*system)->cancelComposition(*id)));
    EXPECT_FALSE(succeeds((*system)->cancelComposition(WindowId{.value = 99})));
}

} // namespace

TEST(SdlWindowSystem, QuittingTheApplicationAsksEveryWindowToClose) {
    const auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value());
    const auto first =
        (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    const auto second =
        (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(first.has_value() && second.has_value());
    static_cast<void>((*system)->pollEvents());
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    ASSERT_TRUE(SDL_PushEvent(&quit));
    EXPECT_EQ((*system)->pollEvents(), (std::vector<coil::platform::WindowEvent>{
                                           coil::platform::CloseRequested{.window = *first},
                                           coil::platform::CloseRequested{.window = *second}}));
}

TEST(SdlWindowSystem, AnAnsweredFileDialogEndsTheWait) {
    const auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value());
    const auto window =
        (*system)->createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    const auto dialogs = coil::platform_sdl3::fileDialogsOf(**system);
    ASSERT_TRUE(window.has_value() && dialogs.has_value());
    static_cast<void>((*system)->pollEvents());
    // SDL refuses this type, so it answers at once, without a desktop.
    EXPECT_TRUE(dialogs->get()
                    .show(*window, {.types = {{.name = "Bad", .extensions = {"a/b"}}}})
                    .has_value());
    static_cast<void>((*system)->pollEvents()); // Takes the wake-up out of SDL's queue.
    // Would outlast the test's time limit if the answer did not end it.
    EXPECT_TRUE((*system)->waitEvents(std::chrono::hours{1}).empty());
    const auto results = dialogs->get().pollResults();
    ASSERT_EQ(results.size(), 1U);
    EXPECT_FALSE(results.front().paths.has_value());
}

TEST(SdlWindowSystem, AnotherThreadCanEndTheWait) {
    const auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value());
    static_cast<void>((*system)->pollEvents());
    std::thread waker{[&system] { (*system)->wake(); }};
    // Would outlast the test's time limit if the other thread did not end it.
    EXPECT_TRUE((*system)->waitEvents(std::chrono::hours{1}).empty());
    waker.join();
}

TEST(SdlWindowSystem, TheClipboardGivesBackTheTextPutOnIt) {
    // The dummy driver keeps a clipboard of its own, apart from the desktop's.
    const auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value());
    const auto clipboard = coil::platform_sdl3::clipboardOf(**system);
    ASSERT_TRUE(clipboard.has_value());
    EXPECT_EQ(clipboard->get().text().value_or("failed"), "");
    EXPECT_TRUE(clipboard->get().setText("añil\n2").has_value());
    EXPECT_EQ(clipboard->get().text().value_or("failed"), "añil\n2");
}

TEST(SdlWindowSystem, DesktopPartsComeOnlyFromAnSdlWindowSystem) {
    coil::platform::testing::FakeWindowSystem fake;
    EXPECT_EQ(coil::platform_sdl3::menuBarOf(fake).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(coil::platform_sdl3::fileDialogsOf(fake).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(coil::platform_sdl3::clipboardOf(fake).error().code(), ErrorCode::InvalidArgument);
    const auto system = createSdlWindowSystem(headless());
    ASSERT_TRUE(system.has_value());
    EXPECT_EQ(coil::platform_sdl3::menuBarOf(**system).error().code(), ErrorCode::Unavailable)
        << "the dummy driver has no desktop";
}

} // namespace coil::platform
