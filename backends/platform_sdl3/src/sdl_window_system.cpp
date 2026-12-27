#include "sdl_clipboard.hpp"
#include "sdl_file_dialogs.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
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
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#ifdef SDL_PLATFORM_MACOS
#include "cocoa_menu_bar.hpp"
#endif

namespace coil::platform_sdl3 {

namespace {

struct SdlWindowDeleter {
    void operator()(SDL_Window* window) const noexcept { SDL_DestroyWindow(window); }
};

using SdlWindowPtr = std::unique_ptr<SDL_Window, SdlWindowDeleter>;

struct SdlCursorDeleter {
    void operator()(SDL_Cursor* cursor) const noexcept { SDL_DestroyCursor(cursor); }
};

using SdlCursorPtr = std::unique_ptr<SDL_Cursor, SdlCursorDeleter>;

struct SdlGamepadDeleter {
    void operator()(SDL_Gamepad* gamepad) const noexcept { SDL_CloseGamepad(gamepad); }
};

using SdlGamepadPtr = std::unique_ptr<SDL_Gamepad, SdlGamepadDeleter>;

/// Pointer ids of fingers and pens, apart from those of mice.
constexpr std::uint64_t kTouchPointers = std::uint64_t{1} << 62U;
constexpr std::uint64_t kPenPointers = std::uint64_t{1} << 63U;
/// SDL_TOUCH_MOUSEID and SDL_PEN_MOUSEID, -1 and -2 as mouse ids, without their C casts.
constexpr SDL_MouseID kTouchMouse = std::numeric_limits<SDL_MouseID>::max();
constexpr SDL_MouseID kPenMouse = std::numeric_limits<SDL_MouseID>::max() - 1U;

/// Whether `event` is a mouse event that SDL made up from a finger or a pen.
bool madeUpByTouchOrPen(const SDL_Event& event) {
    SDL_MouseID which = 0;
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        which = event.motion.which;
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        which = event.button.which;
    }
    return which == kTouchMouse || which == kPenMouse;
}

/// The pointer button for a pen's barrel button `button` (1 and 2), if it is one of those.
std::optional<platform::PointerButton> penButton(Uint8 button) {
    if (button == 1) {
        return platform::PointerButton::Secondary;
    }
    if (button == 2) {
        return platform::PointerButton::Middle;
    }
    return std::nullopt;
}

/// The Coil button for an SDL gamepad button, if there is one.
std::optional<platform::GamepadButton> toGamepadButton(Uint8 button) {
    using platform::GamepadButton;
    switch (static_cast<SDL_GamepadButton>(button)) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return GamepadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST:
        return GamepadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST:
        return GamepadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH:
        return GamepadButton::North;
    case SDL_GAMEPAD_BUTTON_BACK:
        return GamepadButton::Back;
    case SDL_GAMEPAD_BUTTON_START:
        return GamepadButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return GamepadButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return GamepadButton::RightShoulder;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        return GamepadButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return GamepadButton::RightStick;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return GamepadButton::DPadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return GamepadButton::DPadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return GamepadButton::DPadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return GamepadButton::DPadRight;
    default:
        return std::nullopt;
    }
}

/// How many CursorShape values there are; Move is the last.
constexpr std::size_t kCursorShapeCount = static_cast<std::size_t>(platform::CursorShape::Move) + 1;

/// The SDL system cursor for a Coil cursor shape (SPEC-0051).
SDL_SystemCursor toSystemCursor(platform::CursorShape shape) {
    switch (shape) {
    case platform::CursorShape::IBeam:
        return SDL_SYSTEM_CURSOR_TEXT;
    case platform::CursorShape::PointingHand:
        return SDL_SYSTEM_CURSOR_POINTER;
    case platform::CursorShape::ResizeHorizontal:
        return SDL_SYSTEM_CURSOR_EW_RESIZE;
    case platform::CursorShape::ResizeVertical:
        return SDL_SYSTEM_CURSOR_NS_RESIZE;
    case platform::CursorShape::Move:
        return SDL_SYSTEM_CURSOR_MOVE;
    case platform::CursorShape::Arrow:
        break;
    }
    return SDL_SYSTEM_CURSOR_DEFAULT;
}

std::unexpected<Error> sdlFailure(ErrorCode code, std::string_view what) {
    return makeUnexpected(code, std::format("{}: {}", what, SDL_GetError()));
}

/// Creates the SDL window for `desc` with `flags`, at desc.position if set, otherwise where the OS
/// chooses (SPEC-0052). Null on failure, with SDL_GetError() set.
SDL_Window* createSdlWindow(const platform::WindowDesc& desc, SDL_WindowFlags flags) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (props == 0) {
        return nullptr;
    }
    // Without X and Y properties SDL lets the OS choose the position.
    const bool placed =
        !desc.position.has_value() ||
        (SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, desc.position->x) &&
         SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, desc.position->y));
    SDL_Window* window = nullptr;
    if (placed &&
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, desc.title.c_str()) &&
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, desc.size.width) &&
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, desc.size.height) &&
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                              static_cast<Sint64>(flags))) {
        window = SDL_CreateWindowWithProperties(props);
    }
    SDL_DestroyProperties(props);
    return window;
}

std::unexpected<Error> notFound(platform::WindowId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("no window with id {}", id.value));
}

std::unexpected<Error> invalidSize(platform::WindowSize size) {
    return makeUnexpected(
        ErrorCode::InvalidArgument,
        std::format("window size must be positive, got {}x{}", size.width, size.height));
}

/// Each bound has positive dimensions, and min <= max in both dimensions (SPEC-0011 rule 1).
bool validLimits(const platform::WindowSizeLimits& limits) {
    const auto positive = [](platform::WindowSize size) {
        return size.width > 0 && size.height > 0;
    };
    if ((limits.min && !positive(*limits.min)) || (limits.max && !positive(*limits.max))) {
        return false;
    }
    if (limits.min && limits.max) {
        return limits.min->width <= limits.max->width && limits.min->height <= limits.max->height;
    }
    return true;
}

bool withinLimits(platform::WindowSize size, const platform::WindowSizeLimits& limits) {
    if (limits.min && (size.width < limits.min->width || size.height < limits.min->height)) {
        return false;
    }
    return !limits.max || (size.width <= limits.max->width && size.height <= limits.max->height);
}

std::unexpected<Error> invalidLimits() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "window size limits need positive bounds with min <= max");
}

/// Applies valid limits to an SDL window; 0x0 means "no bound" to SDL. SDL refuses a minimum above
/// the current maximum, so the maximum is cleared first (SPEC-0011 rule 8). SDL then clamps the
/// window's size, reporting any change as SDL_EVENT_WINDOW_RESIZED.
Expected<void> applyLimits(SDL_Window* window, const platform::WindowSizeLimits& limits) {
    const platform::WindowSize none{};
    const platform::WindowSize min = limits.min.value_or(none);
    const platform::WindowSize max = limits.max.value_or(none);
    if (!SDL_SetWindowMaximumSize(window, 0, 0) ||
        !SDL_SetWindowMinimumSize(window, min.width, min.height) ||
        !SDL_SetWindowMaximumSize(window, max.width, max.height)) {
        return sdlFailure(ErrorCode::Internal, "cannot set window size limits");
    }
    return {};
}

/// The role of an SDL mouse button; nullopt for buttons without one (SPEC-0026 rule 3).
std::optional<platform::PointerButton> toButton(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return platform::PointerButton::Primary;
    case SDL_BUTTON_RIGHT:
        return platform::PointerButton::Secondary;
    case SDL_BUTTON_MIDDLE:
        return platform::PointerButton::Middle;
    case SDL_BUTTON_X1:
        return platform::PointerButton::Back;
    case SDL_BUTTON_X2:
        return platform::PointerButton::Forward;
    default:
        return std::nullopt;
    }
}

/// The Coil key for an SDL keycode; nullopt for keys outside the enum (SPEC-0027 rule 2).
std::optional<platform::Key> toKey(SDL_Keycode key) {
    using platform::Key;
    switch (key) {
    case SDLK_A:
        return Key::A;
    case SDLK_B:
        return Key::B;
    case SDLK_C:
        return Key::C;
    case SDLK_D:
        return Key::D;
    case SDLK_E:
        return Key::E;
    case SDLK_F:
        return Key::F;
    case SDLK_G:
        return Key::G;
    case SDLK_H:
        return Key::H;
    case SDLK_I:
        return Key::I;
    case SDLK_J:
        return Key::J;
    case SDLK_K:
        return Key::K;
    case SDLK_L:
        return Key::L;
    case SDLK_M:
        return Key::M;
    case SDLK_N:
        return Key::N;
    case SDLK_O:
        return Key::O;
    case SDLK_P:
        return Key::P;
    case SDLK_Q:
        return Key::Q;
    case SDLK_R:
        return Key::R;
    case SDLK_S:
        return Key::S;
    case SDLK_T:
        return Key::T;
    case SDLK_U:
        return Key::U;
    case SDLK_V:
        return Key::V;
    case SDLK_W:
        return Key::W;
    case SDLK_X:
        return Key::X;
    case SDLK_Y:
        return Key::Y;
    case SDLK_Z:
        return Key::Z;
    case SDLK_0:
        return Key::Digit0;
    case SDLK_1:
        return Key::Digit1;
    case SDLK_2:
        return Key::Digit2;
    case SDLK_3:
        return Key::Digit3;
    case SDLK_4:
        return Key::Digit4;
    case SDLK_5:
        return Key::Digit5;
    case SDLK_6:
        return Key::Digit6;
    case SDLK_7:
        return Key::Digit7;
    case SDLK_8:
        return Key::Digit8;
    case SDLK_9:
        return Key::Digit9;
    case SDLK_F1:
        return Key::F1;
    case SDLK_F2:
        return Key::F2;
    case SDLK_F3:
        return Key::F3;
    case SDLK_F4:
        return Key::F4;
    case SDLK_F5:
        return Key::F5;
    case SDLK_F6:
        return Key::F6;
    case SDLK_F7:
        return Key::F7;
    case SDLK_F8:
        return Key::F8;
    case SDLK_F9:
        return Key::F9;
    case SDLK_F10:
        return Key::F10;
    case SDLK_F11:
        return Key::F11;
    case SDLK_F12:
        return Key::F12;
    case SDLK_RETURN:
        return Key::Enter;
    case SDLK_ESCAPE:
        return Key::Escape;
    case SDLK_BACKSPACE:
        return Key::Backspace;
    case SDLK_TAB:
        return Key::Tab;
    case SDLK_SPACE:
        return Key::Space;
    case SDLK_LEFT:
        return Key::Left;
    case SDLK_RIGHT:
        return Key::Right;
    case SDLK_UP:
        return Key::Up;
    case SDLK_DOWN:
        return Key::Down;
    case SDLK_HOME:
        return Key::Home;
    case SDLK_END:
        return Key::End;
    case SDLK_PAGEUP:
        return Key::PageUp;
    case SDLK_PAGEDOWN:
        return Key::PageDown;
    case SDLK_INSERT:
        return Key::Insert;
    case SDLK_DELETE:
        return Key::Delete;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        return Key::Shift;
    case SDLK_LCTRL:
    case SDLK_RCTRL:
        return Key::Control;
    case SDLK_LALT:
    case SDLK_RALT:
        return Key::Alt;
    case SDLK_LGUI:
    case SDLK_RGUI:
        return Key::Super;
    default:
        return std::nullopt;
    }
}

/// Held modifiers, either side counting (SPEC-0027 rule 3).
platform::KeyModifiers toModifiers(SDL_Keymod mod) {
    return platform::KeyModifiers{.shift = (mod & SDL_KMOD_SHIFT) != 0,
                                  .control = (mod & SDL_KMOD_CTRL) != 0,
                                  .alt = (mod & SDL_KMOD_ALT) != 0,
                                  .super = (mod & SDL_KMOD_GUI) != 0};
}

/// Positive timeout in whole milliseconds, rounded up and clamped to SDL's Sint32 range
/// (SPEC-0009 rule 7). Callers never pass zero or negative values.
Sint32 toSdlTimeout(platform::Clock::Duration timeout) {
    const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(timeout).count();
    return static_cast<Sint32>(
        std::min<std::int64_t>(milliseconds, std::numeric_limits<Sint32>::max()));
}

/// Ends a wait for events. May be called on any thread.
void wakeWait() noexcept {
    SDL_Event event{};
    event.type = SDL_EVENT_USER;
    // Fails only if SDL is shutting down or its queue is full; then nothing waits.
    static_cast<void>(SDL_PushEvent(&event));
}

/// This process's menu bar, or nullptr where the platform (or SDL's video driver) has none.
std::unique_ptr<platform::MenuBar> makeMenuBar() {
#ifdef SDL_PLATFORM_MACOS
    const char* const driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::string_view{driver} == "cocoa") {
        return createCocoaMenuBar(&wakeWait);
    }
#endif
    return nullptr;
}

/// WindowSystem backed by SDL3. Owns SDL's video subsystem for its lifetime (SPEC-0005). Also the
/// InputSource for its windows, sharing SDL's event queue (SPEC-0026 Q1).
class SdlWindowSystem final : public platform::WindowSystem, public platform::InputSource {
private:
    struct Window {
        platform::WindowId id;
        SdlWindowPtr handle;
        platform::WindowSizeLimits limits; ///< As last set through the port.
        float reportedScale = 0.0F;        ///< Last scale reported: at creation or by ScaleChanged.
        platform::CursorShape cursor = platform::CursorShape::Arrow; ///< As last set (SPEC-0051).
        platform::WindowId parent; ///< A popup's; 0 for a window of its own.
    };

    /// The live window with `id`, or nullptr.
    [[nodiscard]] auto* find(this auto& self, platform::WindowId id) {
        const auto it = std::ranges::find(self.m_windows, id, &Window::id);
        return it == self.m_windows.end() ? nullptr : &*it;
    }

    /// The live window owning `handle`, or nullptr.
    [[nodiscard]] auto* findByHandle(this auto& self, const SDL_Window* handle) {
        const auto it = std::ranges::find(self.m_windows, handle,
                                          [](const Window& window) { return window.handle.get(); });
        return it == self.m_windows.end() ? nullptr : &*it;
    }

    /// Appends the Coil event for `event`, if it maps to one for a live window (SPEC-0006 rules 4,
    /// 5).
    void translate(const SDL_Event& event, std::vector<platform::WindowEvent>& events) {
        if (event.type == SDL_EVENT_WINDOW_MOUSE_ENTER) {
            // SDL's cursor is shared by every window: the entered window's shape takes over
            // (SPEC-0051 rule 2).
            if (const Window* entered = findByHandle(SDL_GetWindowFromEvent(&event))) {
                showCursor(entered->cursor);
            }
            return;
        }
        if (event.type == SDL_EVENT_QUIT) {
            // Quitting the application (macOS: Command+Q) asks each of its windows to close.
            for (const Window& window : m_windows) {
                events.emplace_back(platform::CloseRequested{.window = window.id});
            }
            return;
        }
        if (event.type == SDL_EVENT_USER) {
            m_woken = true;
            return;
        }
        if (event.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
            event.type != SDL_EVENT_WINDOW_RESIZED &&
            event.type != SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
            return;
        }
        Window* window = findByHandle(SDL_GetWindowFromEvent(&event));
        if (window == nullptr) {
            return;
        }
        if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            events.emplace_back(platform::CloseRequested{.window = window->id});
        } else if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
            // The SDL event carries no value; a failed query (0.0) drops it (SPEC-0013 rule 8).
            // An unchanged scale is not a change (rule 4, amendment C): SDL also queues the scale
            // change that happens while a high-density window is being created.
            const float scale = SDL_GetWindowPixelDensity(window->handle.get());
            if (scale > 0.0F && scale != window->reportedScale) {
                window->reportedScale = scale;
                // SDL does not coalesce these: keep one per window, the newest last (rule 4).
                std::erase_if(events, [id = window->id](const platform::WindowEvent& pending) {
                    const auto* same = std::get_if<platform::ScaleChanged>(&pending);
                    return same != nullptr && same->window == id;
                });
                events.emplace_back(platform::ScaleChanged{.window = window->id, .scale = scale});
            }
        } else {
            // SDL reports the new logical size in data1/data2 (SPEC-0010 rule 7).
            events.emplace_back(platform::Resized{
                .window = window->id,
                .size = {.width = event.window.data1, .height = event.window.data2}});
        }
    }

    /// Gathers the files of a drop on a live window: SDL sends one event per file between
    /// DROP_BEGIN and DROP_COMPLETE, and Coil reports them as one FilesDropped at the complete.
    void translateDrop(const SDL_Event& event, std::vector<platform::RawInputEvent>& input) {
        const Window* window = findByHandle(SDL_GetWindowFromEvent(&event));
        if (window == nullptr) {
            return;
        }
        const auto pending =
            std::ranges::find(m_drops, window->id, &platform::FilesDropped::window);
        if (event.type == SDL_EVENT_DROP_BEGIN) {
            if (pending != m_drops.end()) {
                pending->paths.clear();
            }
        } else if (event.type == SDL_EVENT_DROP_FILE) {
            if (event.drop.data == nullptr || *event.drop.data == '\0') {
                return;
            }
            platform::FilesDropped& drop =
                pending != m_drops.end()
                    ? *pending
                    : m_drops.emplace_back(platform::FilesDropped{.window = window->id});
            drop.position = Point{.x = event.drop.x, .y = event.drop.y};
            drop.paths.emplace_back(event.drop.data);
            drop.time = platform::InputTimestamp{event.common.timestamp};
        } else if (pending != m_drops.end()) { // SDL_EVENT_DROP_COMPLETE
            platform::FilesDropped drop = std::move(*pending);
            m_drops.erase(pending);
            if (!drop.paths.empty()) {
                input.emplace_back(std::move(drop));
            }
        }
    }

    /// Appends the Coil input event for `event`, if it is a pointer event for a live window
    /// (SPEC-0026 rules 2-5).
    void translateInput(const SDL_Event& event, std::vector<platform::RawInputEvent>& input) {
        if (event.type == SDL_EVENT_DROP_BEGIN || event.type == SDL_EVENT_DROP_FILE ||
            event.type == SDL_EVENT_DROP_COMPLETE) {
            translateDrop(event, input);
            return;
        }
        if (translateTouch(event, input) || translatePen(event, input) ||
            translateGamepad(event, input)) {
            return;
        }
        // Mouse events that SDL made up from fingers or pens: those come as themselves.
        const bool fromTouchOrPen = madeUpByTouchOrPen(event);
        if (fromTouchOrPen) {
            return;
        }
        if (event.type != SDL_EVENT_MOUSE_MOTION && event.type != SDL_EVENT_MOUSE_BUTTON_DOWN &&
            event.type != SDL_EVENT_MOUSE_BUTTON_UP && event.type != SDL_EVENT_MOUSE_WHEEL &&
            event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP &&
            event.type != SDL_EVENT_TEXT_INPUT && event.type != SDL_EVENT_TEXT_EDITING) {
            return;
        }
        const Window* window = findByHandle(SDL_GetWindowFromEvent(&event));
        if (window == nullptr) {
            return;
        }
        const platform::InputTimestamp time{event.common.timestamp};
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
            translateKey(event.key, window->id, time, input);
        } else if (event.type == SDL_EVENT_TEXT_INPUT) {
            // Empty text is not an event (SPEC-0027 rule 4).
            if (event.text.text != nullptr && *event.text.text != '\0') {
                input.emplace_back(platform::TextEntered{
                    .window = window->id, .text = std::string{event.text.text}, .time = time});
            }
        } else if (event.type == SDL_EVENT_TEXT_EDITING) {
            input.emplace_back(composing(event.edit, window->id, time));
        } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
            input.emplace_back(
                platform::PointerMoved{.window = window->id,
                                       .pointer = {.value = event.motion.which},
                                       .position = {.x = event.motion.x, .y = event.motion.y},
                                       .time = time});
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            // Positive y is away from the user; flipped devices report the opposite (rule 4).
            const float sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0F : 1.0F;
            input.emplace_back(platform::PointerScrolled{
                .window = window->id,
                .pointer = {.value = event.wheel.which},
                .position = {.x = event.wheel.mouse_x, .y = event.wheel.mouse_y},
                .deltaX = sign * event.wheel.x,
                .deltaY = sign * event.wheel.y,
                .time = time});
        } else if (const auto button = toButton(event.button.button)) {
            const platform::PointerId pointer{.value = event.button.which};
            const Point position{.x = event.button.x, .y = event.button.y};
            if (event.button.down) {
                input.emplace_back(platform::PointerPressed{
                    .window = window->id,
                    .pointer = pointer,
                    .button = *button,
                    .position = position,
                    .modifiers = toModifiers(SDL_GetModState()),
                    .clicks = std::max<std::uint32_t>(event.button.clicks, 1U),
                    .time = time});
            } else {
                input.emplace_back(platform::PointerReleased{.window = window->id,
                                                             .pointer = pointer,
                                                             .button = *button,
                                                             .position = position,
                                                             .time = time});
            }
        }
    }

    /// TextComposing for `event`, whose cursor and selection SDL counts in characters.
    static platform::TextComposing composing(const SDL_TextEditingEvent& event,
                                             platform::WindowId window,
                                             platform::InputTimestamp time) {
        std::string text = event.text != nullptr ? std::string{event.text} : std::string{};
        const std::size_t cursor = byteOffset(text, std::max(event.start, 0));
        const std::size_t end =
            byteOffset(text, std::max(event.start, 0) + std::max(event.length, 0));
        return platform::TextComposing{.window = window,
                                       .text = std::move(text),
                                       .cursor = cursor,
                                       .selected = end - cursor,
                                       .time = time};
    }

    /// The byte offset of the character `characters` characters into UTF-8 `text`, or its size if
    /// it has fewer.
    static std::size_t byteOffset(std::string_view text, std::int32_t characters) {
        std::size_t at = 0;
        for (std::int32_t counted = 0; at < text.size() && counted < characters; ++counted) {
            ++at;
            while (at < text.size() && (static_cast<unsigned char>(text.at(at)) & 0xC0U) == 0x80U) {
                ++at; // A continuation byte.
            }
        }
        return at;
    }

    /// Appends the pointer events of a finger on a touch screen; false if `event` is not one.
    bool translateTouch(const SDL_Event& event, std::vector<platform::RawInputEvent>& input) const {
        if (event.type != SDL_EVENT_FINGER_DOWN && event.type != SDL_EVENT_FINGER_MOTION &&
            event.type != SDL_EVENT_FINGER_UP && event.type != SDL_EVENT_FINGER_CANCELED) {
            return false;
        }
        const SDL_TouchFingerEvent& finger = event.tfinger;
        const Window* window = findByHandle(SDL_GetWindowFromID(finger.windowID));
        int width = 0;
        int height = 0;
        if (window == nullptr || !SDL_GetWindowSize(window->handle.get(), &width, &height)) {
            return true;
        }
        // SDL gives fingers from 0 to 1 across the window.
        const Point at{.x = finger.x * static_cast<float>(width),
                       .y = finger.y * static_cast<float>(height)};
        const platform::PointerId pointer{.value = kTouchPointers |
                                                   (finger.fingerID & (kTouchPointers - 1U))};
        const platform::InputTimestamp time{event.common.timestamp};
        if (event.type == SDL_EVENT_FINGER_DOWN) {
            input.emplace_back(platform::PointerPressed{.window = window->id,
                                                        .pointer = pointer,
                                                        .position = at,
                                                        .modifiers = toModifiers(SDL_GetModState()),
                                                        .time = time,
                                                        .kind = platform::PointerKind::Touch,
                                                        .pressure = finger.pressure});
        } else if (event.type == SDL_EVENT_FINGER_MOTION) {
            input.emplace_back(platform::PointerMoved{.window = window->id,
                                                      .pointer = pointer,
                                                      .position = at,
                                                      .time = time,
                                                      .kind = platform::PointerKind::Touch,
                                                      .pressure = finger.pressure});
        } else {
            input.emplace_back(platform::PointerReleased{.window = window->id,
                                                         .pointer = pointer,
                                                         .position = at,
                                                         .time = time,
                                                         .kind = platform::PointerKind::Touch});
        }
        return true;
    }

    /// Appends the pointer events of a pen; false if `event` is not one. The tip is Primary, the
    /// first two barrel buttons Secondary and Middle.
    bool translatePen(const SDL_Event& event, std::vector<platform::RawInputEvent>& input) {
        const bool pen = event.type == SDL_EVENT_PEN_DOWN || event.type == SDL_EVENT_PEN_UP ||
                         event.type == SDL_EVENT_PEN_MOTION ||
                         event.type == SDL_EVENT_PEN_BUTTON_DOWN ||
                         event.type == SDL_EVENT_PEN_BUTTON_UP || event.type == SDL_EVENT_PEN_AXIS;
        if (!pen) {
            return false;
        }
        const Window* window = findByHandle(SDL_GetWindowFromEvent(&event));
        if (window == nullptr) {
            return true;
        }
        const platform::InputTimestamp time{event.common.timestamp};
        if (event.type == SDL_EVENT_PEN_AXIS) {
            if (event.paxis.axis == SDL_PEN_AXIS_PRESSURE) {
                pressureOf(event.paxis.which) = event.paxis.value;
                input.emplace_back(penMoved(*window, event.paxis.which,
                                            {.x = event.paxis.x, .y = event.paxis.y}, time));
            }
            return true;
        }
        if (event.type == SDL_EVENT_PEN_MOTION) {
            input.emplace_back(penMoved(*window, event.pmotion.which,
                                        {.x = event.pmotion.x, .y = event.pmotion.y}, time));
            return true;
        }
        std::optional<platform::PointerButton> button = platform::PointerButton::Primary;
        bool down = event.ptouch.down;
        Point at{.x = event.ptouch.x, .y = event.ptouch.y};
        if (event.type == SDL_EVENT_PEN_BUTTON_DOWN || event.type == SDL_EVENT_PEN_BUTTON_UP) {
            button = penButton(event.pbutton.button);
            down = event.pbutton.down;
            at = {.x = event.pbutton.x, .y = event.pbutton.y};
        }
        if (!button) {
            return true;
        }
        const platform::PointerId pointer{.value = kPenPointers | event.ptouch.which};
        if (down) {
            input.emplace_back(
                platform::PointerPressed{.window = window->id,
                                         .pointer = pointer,
                                         .button = *button,
                                         .position = at,
                                         .modifiers = toModifiers(SDL_GetModState()),
                                         .time = time,
                                         .kind = platform::PointerKind::Pen,
                                         .pressure = pressureOf(event.ptouch.which)});
        } else {
            input.emplace_back(platform::PointerReleased{.window = window->id,
                                                         .pointer = pointer,
                                                         .button = *button,
                                                         .position = at,
                                                         .time = time,
                                                         .kind = platform::PointerKind::Pen});
        }
        return true;
    }

    /// How hard pen `pen` pressed last, 0 until it says.
    float& pressureOf(SDL_PenID pen) {
        const auto known =
            std::ranges::find(m_penPressures, pen, &std::pair<SDL_PenID, float>::first);
        if (known != m_penPressures.end()) {
            return known->second;
        }
        return m_penPressures.emplace_back(pen, 0.0F).second;
    }

    platform::PointerMoved penMoved(const Window& window, SDL_PenID pen, Point at,
                                    platform::InputTimestamp time) {
        return platform::PointerMoved{.window = window.id,
                                      .pointer = {.value = kPenPointers | pen},
                                      .position = at,
                                      .time = time,
                                      .kind = platform::PointerKind::Pen,
                                      .pressure = pressureOf(pen)};
    }

    /// Opens and closes gamepads as they come and go, and appends their button events for the
    /// window with the keyboard focus, or else the first; false if `event` is not a gamepad's.
    bool translateGamepad(const SDL_Event& event, std::vector<platform::RawInputEvent>& input) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            if (SDL_Gamepad* opened = SDL_OpenGamepad(event.gdevice.which)) {
                m_gamepads.emplace_back(opened);
            }
            return true;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            std::erase_if(m_gamepads, [&event](const SdlGamepadPtr& gamepad) {
                return SDL_GetGamepadID(gamepad.get()) == event.gdevice.which;
            });
            return true;
        }
        if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
            event.type != SDL_EVENT_GAMEPAD_BUTTON_UP) {
            return false;
        }
        const Window* window = findByHandle(SDL_GetKeyboardFocus());
        if (window == nullptr && !m_windows.empty()) {
            window = &m_windows.front();
        }
        const std::optional<platform::GamepadButton> button = toGamepadButton(event.gbutton.button);
        if (window == nullptr || !button) {
            return true;
        }
        const platform::GamepadId gamepad{.value = event.gbutton.which};
        const platform::InputTimestamp time{event.common.timestamp};
        if (event.gbutton.down) {
            input.emplace_back(platform::GamepadPressed{
                .window = window->id, .gamepad = gamepad, .button = *button, .time = time});
        } else {
            input.emplace_back(platform::GamepadReleased{
                .window = window->id, .gamepad = gamepad, .button = *button, .time = time});
        }
        return true;
    }

    /// Appends KeyPressed or KeyReleased for a key in the enum (SPEC-0027 rules 1-3).
    static void translateKey(const SDL_KeyboardEvent& event, platform::WindowId window,
                             platform::InputTimestamp time,
                             std::vector<platform::RawInputEvent>& input) {
        const auto key = toKey(event.key);
        if (!key) {
            return;
        }
        const platform::KeyModifiers modifiers = toModifiers(event.mod);
        if (event.down) {
            input.emplace_back(platform::KeyPressed{.window = window,
                                                    .key = *key,
                                                    .modifiers = modifiers,
                                                    .repeat = event.repeat,
                                                    .time = time});
        } else {
            input.emplace_back(platform::KeyReleased{
                .window = window, .key = *key, .modifiers = modifiers, .time = time});
        }
    }

    /// Drains SDL's queue into both ports' buffers, so neither loses the other's events (rule 6).
    void pump(const SDL_Event* first = nullptr) {
        if (first != nullptr) {
            translate(*first, m_pendingEvents);
            translateInput(*first, m_pendingInput);
        }
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            translate(event, m_pendingEvents);
            translateInput(event, m_pendingInput);
        }
    }

    /// Removes and returns the buffered `events`, without those of windows destroyed since they
    /// were translated (SPEC-0006 rule 4, SPEC-0026 rule 5).
    template <typename Event>
    [[nodiscard]] std::vector<Event> takeLive(std::vector<Event>& events) const {
        std::vector<Event> live = std::exchange(events, {});
        std::erase_if(live, [this](const Event& event) {
            return find(std::visit([](const auto& alternative) { return alternative.window; },
                                   event)) == nullptr;
        });
        return live;
    }

    /// Shows `shape` as SDL's cursor, creating the system cursor the first time. A shape the
    /// platform lacks leaves the current cursor as it is (SPEC-0051 rule 3).
    void showCursor(platform::CursorShape shape) {
        SdlCursorPtr& cursor = m_cursors.at(static_cast<std::size_t>(shape));
        if (!cursor) {
            cursor.reset(SDL_CreateSystemCursor(toSystemCursor(shape)));
        }
        if (cursor) {
            SDL_SetCursor(cursor.get());
        }
    }

    std::vector<Window> m_windows; ///< Live windows, in creation order.
    /// System cursors made so far, by CursorShape value; destroyed with the video subsystem.
    std::array<SdlCursorPtr, kCursorShapeCount> m_cursors;
    std::vector<platform::WindowEvent> m_pendingEvents;  ///< Translated, not yet polled.
    std::vector<platform::RawInputEvent> m_pendingInput; ///< Translated, not yet polled.
    /// Drops under way (begun, not yet complete), one per window.
    std::vector<platform::FilesDropped> m_drops;
    bool m_woken = false;                  ///< wakeWait() was called since the last wait.
    std::vector<SdlGamepadPtr> m_gamepads; ///< Those connected.
    std::vector<std::pair<SDL_PenID, float>> m_penPressures; ///< Each pen's last pressure.
    std::uint64_t m_nextId = 1;                   ///< Next id to issue; ids are never reused.
    std::unique_ptr<platform::MenuBar> m_menuBar; ///< Made when first asked for.
    SdlClipboard m_clipboard;
    SdlFileDialogs m_fileDialogs{[this](platform::WindowId id) { return sdlWindow(id); },
                                 &wakeWait};
    SdlWindowSystemOptions m_options;

public:
    explicit SdlWindowSystem(SdlWindowSystemOptions options)
        : m_options{std::move(options)} {}

    ~SdlWindowSystem() override {
        m_menuBar.reset();
        // Windows and cursors must go before the video subsystem shuts down; popups, which come
        // after their parents, before them.
        while (!m_windows.empty()) {
            m_windows.pop_back();
        }
        m_cursors = {};
        m_gamepads.clear();
        if (m_options.gamepads) {
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    SdlWindowSystem(const SdlWindowSystem&) = delete;
    SdlWindowSystem& operator=(const SdlWindowSystem&) = delete;
    SdlWindowSystem(SdlWindowSystem&&) = delete;
    SdlWindowSystem& operator=(SdlWindowSystem&&) = delete;

    [[nodiscard]] Expected<platform::WindowId>
    createWindow(const platform::WindowDesc& desc) override {
        if (desc.size.width <= 0 || desc.size.height <= 0) {
            return invalidSize(desc.size);
        }
        if (!validLimits(desc.limits)) {
            return invalidLimits();
        }
        if (!withinLimits(desc.size, desc.limits)) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  std::format("window size {}x{} is outside its limits",
                                              desc.size.width, desc.size.height));
        }
        if (desc.popup) {
            return createPopup(desc, *desc.popup);
        }
        // Full-density back buffer where the display has one, e.g. Retina (SPEC-0013 rule 9).
        SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (desc.resizable) {
            flags |= SDL_WINDOW_RESIZABLE;
        }
        if (m_options.openGl) {
            flags |= SDL_WINDOW_OPENGL;
        }
        if (m_options.metal) {
            flags |= SDL_WINDOW_METAL;
        }
        if (m_options.vulkan) {
            flags |= SDL_WINDOW_VULKAN;
        }
        if (m_options.hiddenWindows) {
            flags |= SDL_WINDOW_HIDDEN;
        }
        SdlWindowPtr handle{createSdlWindow(desc, flags)};
        if (!handle) {
            return sdlFailure(ErrorCode::Internal, "SDL_CreateWindow failed");
        }
        if (desc.limits != platform::WindowSizeLimits{}) {
            if (auto applied = applyLimits(handle.get(), desc.limits); !applied) {
                return std::unexpected{std::move(applied.error())};
            }
        }
        // Text arrives without the application asking, for now (SPEC-0027 rule 5, Q4).
        if (!SDL_StartTextInput(handle.get())) {
            return sdlFailure(ErrorCode::Internal, "SDL_StartTextInput failed");
        }
        return adopt(std::move(handle), desc.limits, {});
    }

    /// Creates the popup `desc` describes.
    [[nodiscard]] Expected<platform::WindowId>
    createPopup(const platform::WindowDesc& desc, const platform::PopupPlacement& placement) {
        const Window* parent = find(placement.parent);
        if (parent == nullptr) {
            return notFound(placement.parent);
        }
        if (desc.position || desc.resizable) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  "a popup window has neither a position nor a frame to resize");
        }
        SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        flags |= placement.kind == platform::PopupKind::Menu ? SDL_WINDOW_POPUP_MENU
                                                             : SDL_WINDOW_TOOLTIP;
        if (m_options.openGl) {
            flags |= SDL_WINDOW_OPENGL;
        }
        if (m_options.metal) {
            flags |= SDL_WINDOW_METAL;
        }
        if (m_options.vulkan) {
            flags |= SDL_WINDOW_VULKAN;
        }
        if (m_options.hiddenWindows) {
            flags |= SDL_WINDOW_HIDDEN;
        }
        SdlWindowPtr handle{SDL_CreatePopupWindow(parent->handle.get(), placement.x, placement.y,
                                                  desc.size.width, desc.size.height, flags)};
        if (!handle) {
            // Most likely a video driver without popups, such as the headless ones.
            return sdlFailure(ErrorCode::Unavailable, "SDL_CreatePopupWindow failed");
        }
        return adopt(std::move(handle), desc.limits, placement.parent);
    }

    /// Keeps `handle` as a new window.
    [[nodiscard]] platform::WindowId adopt(SdlWindowPtr handle,
                                           const platform::WindowSizeLimits& limits,
                                           platform::WindowId parent) {
        const platform::WindowId id{.value = m_nextId++};
        const float scale = SDL_GetWindowPixelDensity(handle.get());
        m_windows.push_back(Window{.id = id,
                                   .handle = std::move(handle),
                                   .limits = limits,
                                   .reportedScale = scale,
                                   .parent = parent});
        return id;
    }

    [[nodiscard]] Expected<void> destroyWindow(platform::WindowId id) override {
        if (find(id) == nullptr) {
            return notFound(id);
        }
        // Its popups first: SDL would destroy them with it, under the handles kept for them.
        std::vector<platform::WindowId> children;
        for (const Window& window : m_windows) {
            if (window.parent == id) {
                children.push_back(window.id);
            }
        }
        for (const platform::WindowId child : children) {
            const bool destroyed = destroyWindow(child).has_value();
            static_cast<void>(destroyed);
        }
        std::erase_if(m_windows, [id](const Window& window) { return window.id == id; });
        return {};
    }

    [[nodiscard]] std::vector<platform::WindowId> windows() const override {
        std::vector<platform::WindowId> ids;
        ids.reserve(m_windows.size());
        for (const Window& window : m_windows) {
            ids.push_back(window.id);
        }
        return ids;
    }

    [[nodiscard]] Expected<std::string> title(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        return std::string{SDL_GetWindowTitle(window->handle.get())};
    }

    [[nodiscard]] Expected<void> setTitle(platform::WindowId id, std::string_view title) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        const std::string terminated{title};
        if (!SDL_SetWindowTitle(window->handle.get(), terminated.c_str())) {
            return sdlFailure(ErrorCode::Internal, "SDL_SetWindowTitle failed");
        }
        return {};
    }

    [[nodiscard]] Expected<platform::WindowSize> size(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        platform::WindowSize result;
        if (!SDL_GetWindowSize(window->handle.get(), &result.width, &result.height)) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowSize failed");
        }
        return result;
    }

    [[nodiscard]] Expected<void> setSize(platform::WindowId id,
                                         platform::WindowSize size) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        if (size.width <= 0 || size.height <= 0) {
            return invalidSize(size);
        }
        // SDL reports the change as SDL_EVENT_WINDOW_RESIZED, and sends none for an unchanged size.
        if (!SDL_SetWindowSize(window->handle.get(), size.width, size.height)) {
            return sdlFailure(ErrorCode::Internal, "SDL_SetWindowSize failed");
        }
        return {};
    }

    [[nodiscard]] Expected<bool> resizable(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        return (SDL_GetWindowFlags(window->handle.get()) & SDL_WINDOW_RESIZABLE) != 0;
    }

    [[nodiscard]] Expected<platform::WindowSizeLimits>
    sizeLimits(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        return window->limits;
    }

    [[nodiscard]] Expected<void> setSizeLimits(platform::WindowId id,
                                               platform::WindowSizeLimits limits) override {
        Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        if (!validLimits(limits)) {
            return invalidLimits();
        }
        if (auto applied = applyLimits(window->handle.get(), limits); !applied) {
            return applied;
        }
        window->limits = limits;
        return {};
    }

    [[nodiscard]] Expected<platform::WindowSize> pixelSize(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        platform::WindowSize result;
        if (!SDL_GetWindowSizeInPixels(window->handle.get(), &result.width, &result.height)) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowSizeInPixels failed");
        }
        return result;
    }

    [[nodiscard]] Expected<void> setCursor(platform::WindowId id,
                                           platform::CursorShape shape) override {
        Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        window->cursor = shape;
        if (SDL_GetMouseFocus() == window->handle.get()) {
            showCursor(shape); // Otherwise shown when the mouse enters the window (rule 2).
        }
        return {};
    }

    [[nodiscard]] Expected<void> setTextInputArea(platform::WindowId id, Rect area) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        // SDL's window coordinates are DIPs, as the pointer positions it reports.
        const SDL_Rect rect{.x = static_cast<int>(std::floor(area.left())),
                            .y = static_cast<int>(std::floor(area.top())),
                            .w = std::max(static_cast<int>(std::ceil(area.size.width)), 1),
                            .h = std::max(static_cast<int>(std::ceil(area.size.height)), 1)};
        if (!SDL_SetTextInputArea(window->handle.get(), &rect, 0)) {
            return sdlFailure(ErrorCode::Internal, "SDL_SetTextInputArea failed");
        }
        return {};
    }

    [[nodiscard]] Expected<void> cancelComposition(platform::WindowId id) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        if (!SDL_ClearComposition(window->handle.get())) {
            return sdlFailure(ErrorCode::Internal, "SDL_ClearComposition failed");
        }
        return {};
    }

    [[nodiscard]] Expected<platform::ScreenPoint> position(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        platform::ScreenPoint result;
        if (!SDL_GetWindowPosition(window->handle.get(), &result.x, &result.y)) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowPosition failed");
        }
        return result;
    }

    [[nodiscard]] Expected<void> setPosition(platform::WindowId id,
                                             platform::ScreenPoint point) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        if (!SDL_SetWindowPosition(window->handle.get(), point.x, point.y)) {
            return sdlFailure(ErrorCode::Internal, "SDL_SetWindowPosition failed");
        }
        // Some platforms move windows asynchronously; wait so position() reports the move.
        static_cast<void>(SDL_SyncWindow(window->handle.get()));
        return {};
    }

    [[nodiscard]] Expected<float> displayScale(platform::WindowId id) const override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        const float scale = SDL_GetWindowPixelDensity(window->handle.get());
        if (scale <= 0.0F) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowPixelDensity failed");
        }
        return scale;
    }

    /// Writes into the window surface, which has the window's pixel size, then shows it
    /// (SPEC-0022 rule 5).
    [[nodiscard]] Expected<void> presentImage(platform::WindowId id, const Image& image) override {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        if (m_options.metal || m_options.vulkan) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  "presentImage is not supported on Metal or Vulkan windows");
        }
        SDL_Surface* surface = SDL_GetWindowSurface(window->handle.get());
        if (surface == nullptr) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowSurface failed");
        }
        if (std::cmp_greater(image.width(), std::numeric_limits<int>::max() / 4)) {
            return makeUnexpected(ErrorCode::InvalidArgument, "image too wide to present");
        }
        // Pixels the image does not cover are opaque black (SPEC-0022 rule 1).
        const int width =
            std::cmp_less(image.width(), surface->w) ? static_cast<int>(image.width()) : surface->w;
        const int height = std::cmp_less(image.height(), surface->h)
                               ? static_cast<int>(image.height())
                               : surface->h;
        if (width < surface->w || height < surface->h) {
            const Uint32 black = SDL_MapSurfaceRGBA(surface, 0, 0, 0, 255);
            if (!SDL_FillSurfaceRect(surface, nullptr, black)) {
                return sdlFailure(ErrorCode::Internal, "SDL_FillSurfaceRect failed");
            }
        }
        if (width == 0 || height == 0) {
            return updateSurface(*window);
        }
        // Composited over black and converted into the surface in one call: premultiplying a
        // straight-alpha colour is compositing it over black, and the surface keeps no alpha.
        // Pixel is laid out as SDL's RGBA32 (r, g, b, a bytes).
        static_assert(sizeof(Pixel) == 4);
        if (SDL_MUSTLOCK(surface) && !SDL_LockSurface(surface)) {
            return sdlFailure(ErrorCode::Internal, "SDL_LockSurface failed");
        }
        const bool converted =
            SDL_PremultiplyAlpha(width, height, SDL_PIXELFORMAT_RGBA32, image.pixels().data(),
                                 static_cast<int>(image.width()) * 4, surface->format,
                                 surface->pixels, surface->pitch, false);
        if (SDL_MUSTLOCK(surface)) {
            SDL_UnlockSurface(surface);
        }
        if (!converted) {
            return sdlFailure(ErrorCode::Internal, "SDL_PremultiplyAlpha failed");
        }
        return updateSurface(*window);
    }

    /// Shows the window surface's contents.
    [[nodiscard]] static Expected<void> updateSurface(const Window& window) {
        if (!SDL_UpdateWindowSurface(window.handle.get())) {
            return sdlFailure(ErrorCode::Internal, "SDL_UpdateWindowSurface failed");
        }
        return {};
    }

    [[nodiscard]] std::vector<platform::WindowEvent> pollEvents() override {
        pump();
        return takeLive(m_pendingEvents);
    }

    [[nodiscard]] std::vector<platform::WindowEvent>
    waitEvents(platform::Clock::Duration timeout) override {
        std::vector<platform::WindowEvent> events = pollEvents();
        // Pending input also ends the wait: the caller polls it next (SPEC-0026 rule 7).
        // So does a menu entry chosen or a file dialog answered meanwhile (ADR-0021).
        if (std::exchange(m_woken, false) || !events.empty() || !m_pendingInput.empty() ||
            timeout <= platform::Clock::Duration::zero()) {
            return events;
        }
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, toSdlTimeout(timeout))) {
            pump(&event);
        }
        return takeLive(m_pendingEvents);
    }

    void wake() noexcept override { wakeWait(); }

    [[nodiscard]] std::vector<platform::RawInputEvent> pollInput() override {
        pump();
        return takeLive(m_pendingInput);
    }

    /// The menu bar, or nullptr where there is none.
    [[nodiscard]] platform::MenuBar* menuBar() {
        if (!m_menuBar) {
            m_menuBar = makeMenuBar();
        }
        return m_menuBar.get();
    }

    [[nodiscard]] platform::FileDialogs& fileDialogs() noexcept { return m_fileDialogs; }

    [[nodiscard]] platform::Clipboard& clipboard() noexcept { return m_clipboard; }

    /// Whether windows get a GL back buffer.
    [[nodiscard]] bool openGl() const noexcept { return m_options.openGl; }

    /// Whether windows get a Metal-backed view.
    [[nodiscard]] bool metal() const noexcept { return m_options.metal; }

    /// Whether windows get a Vulkan-capable surface.
    [[nodiscard]] bool vulkan() const noexcept { return m_options.vulkan; }

    /// The SDL window of a live window, or nullptr.
    [[nodiscard]] SDL_Window* sdlWindow(platform::WindowId id) const noexcept {
        const Window* window = find(id);
        return window == nullptr ? nullptr : window->handle.get();
    }

    /// SDL's id for a live window (SPEC-0006 sdlWindowId).
    [[nodiscard]] Expected<std::uint32_t> sdlWindowId(platform::WindowId id) const {
        const Window* window = find(id);
        if (window == nullptr) {
            return notFound(id);
        }
        const SDL_WindowID sdlId = SDL_GetWindowID(window->handle.get());
        if (sdlId == 0) {
            return sdlFailure(ErrorCode::Internal, "SDL_GetWindowID failed");
        }
        return sdlId;
    }
};

} // namespace

Expected<std::unique_ptr<platform::WindowSystem>>
createSdlWindowSystem(const SdlWindowSystemOptions& options) {
    const int graphicsApiCount = static_cast<int>(options.openGl) +
                                 static_cast<int>(options.metal) +
                                 static_cast<int>(options.vulkan);
    if (graphicsApiCount > 1) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "at most one of openGl, metal, and vulkan may be enabled");
    }
    if (SDL_WasInit(SDL_INIT_VIDEO) != 0) {
        return makeUnexpected(ErrorCode::Unavailable, "SDL video subsystem is already initialized");
    }
    if (options.videoDriver.empty()) {
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    } else {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, options.videoDriver.c_str());
    }
    // Closing the last window is the application's decision, not a request to quit it.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    // Text being composed comes as TextComposing for the widget to show; the input method still
    // shows its own list of suggestions.
    SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
    // Fingers and pens come as pointers of their own kind, not as a mouse SDL makes up.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "0");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return sdlFailure(ErrorCode::Unavailable, "cannot initialize SDL video");
    }
    SdlWindowSystemOptions used = options;
    // Without gamepads the rest still works.
    used.gamepads = options.gamepads && SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (options.openGl) {
        // GL 4.1 Core, forward compatible: the newest macOS has, and a subset of every later
        // version (ADR-0020 decision 1).
        const bool set =
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4) &&
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1) &&
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) &&
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG) &&
            SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        if (!set) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            return sdlFailure(ErrorCode::Unavailable, "cannot request a GL 4.1 Core context");
        }
    }
    return std::make_unique<SdlWindowSystem>(used);
}

Expected<std::uint32_t> sdlWindowId(const platform::WindowSystem& system, platform::WindowId id) {
    const auto* sdlSystem = dynamic_cast<const SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem");
    }
    return sdlSystem->sdlWindowId(id);
}

Expected<std::reference_wrapper<platform::InputSource>>
inputSourceOf(platform::WindowSystem& system) {
    auto* sdlSystem = dynamic_cast<SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem");
    }
    return std::ref<platform::InputSource>(*sdlSystem);
}

Expected<std::reference_wrapper<platform::Clipboard>> clipboardOf(platform::WindowSystem& system) {
    auto* sdlSystem = dynamic_cast<SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem");
    }
    return std::ref(sdlSystem->clipboard());
}

Expected<std::reference_wrapper<platform::MenuBar>> menuBarOf(platform::WindowSystem& system) {
    auto* sdlSystem = dynamic_cast<SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem");
    }
    platform::MenuBar* const bar = sdlSystem->menuBar();
    if (bar == nullptr) {
        return makeUnexpected(ErrorCode::Unavailable, "this platform has no menu bar");
    }
    return std::ref(*bar);
}

Expected<std::reference_wrapper<platform::FileDialogs>>
fileDialogsOf(platform::WindowSystem& system) {
    auto* sdlSystem = dynamic_cast<SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem");
    }
    return std::ref(sdlSystem->fileDialogs());
}

struct SdlGlContext::Impl {
    Impl(const SdlWindowSystem& system, platform::WindowId window, SDL_GLContext context) noexcept
        : system{&system}
        , window{window}
        , context{context} {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() { SDL_GL_DestroyContext(context); }

    const SdlWindowSystem* system;
    platform::WindowId window;
    SDL_GLContext context;
};

SdlGlContext::SdlGlContext(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

SdlGlContext::~SdlGlContext() = default;

Expected<void> SdlGlContext::makeCurrent() {
    SDL_Window* window = m_impl->system->sdlWindow(m_impl->window);
    if (window == nullptr) {
        return notFound(m_impl->window);
    }
    if (!SDL_GL_MakeCurrent(window, m_impl->context)) {
        return sdlFailure(ErrorCode::Internal, "SDL_GL_MakeCurrent failed");
    }
    return {};
}

Expected<void> SdlGlContext::swapBuffers() {
    SDL_Window* window = m_impl->system->sdlWindow(m_impl->window);
    if (window == nullptr) {
        return notFound(m_impl->window);
    }
    if (!SDL_GL_SwapWindow(window)) {
        return sdlFailure(ErrorCode::Internal, "SDL_GL_SwapWindow failed");
    }
    return {};
}

SdlGlContext::Proc SdlGlContext::procAddress(const char* name) noexcept {
    return SDL_GL_GetProcAddress(name);
}

Expected<std::unique_ptr<SdlGlContext>> createGlContext(platform::WindowSystem& system,
                                                        platform::WindowId id) {
    const auto* sdlSystem = dynamic_cast<const SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr || !sdlSystem->openGl()) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem with openGl");
    }
    SDL_Window* window = sdlSystem->sdlWindow(id);
    if (window == nullptr) {
        return notFound(id);
    }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context == nullptr) {
        return sdlFailure(ErrorCode::Unavailable, "SDL_GL_CreateContext failed");
    }
    auto impl = std::make_unique<SdlGlContext::Impl>(*sdlSystem, id, context);
    // Vsync where available; without it frames are still paced by the FrameScheduler.
    static_cast<void>(SDL_GL_SetSwapInterval(1));
    return std::make_unique<SdlGlContext>(std::move(impl));
}

namespace detail {

[[nodiscard]] Expected<SDL_Window*> metalWindowHandle(platform::WindowSystem& system,
                                                      platform::WindowId id);

Expected<SDL_Window*> metalWindowHandle(platform::WindowSystem& system, platform::WindowId id) {
    const auto* sdlSystem = dynamic_cast<const SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr || !sdlSystem->metal()) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem with metal");
    }
    SDL_Window* window = sdlSystem->sdlWindow(id);
    if (window == nullptr) {
        return notFound(id);
    }
    return window;
}

[[nodiscard]] Expected<SDL_Window*> vulkanWindowHandle(platform::WindowSystem& system,
                                                       platform::WindowId id);

Expected<SDL_Window*> vulkanWindowHandle(platform::WindowSystem& system, platform::WindowId id) {
    const auto* sdlSystem = dynamic_cast<const SdlWindowSystem*>(&system);
    if (sdlSystem == nullptr || !sdlSystem->vulkan()) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "window system was not created by createSdlWindowSystem with vulkan");
    }
    SDL_Window* window = sdlSystem->sdlWindow(id);
    if (window == nullptr) {
        return notFound(id);
    }
    return window;
}

} // namespace detail

} // namespace coil::platform_sdl3
