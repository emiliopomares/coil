#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>

#include <cstddef>
#include <ranges>
#include <utility>
#include <variant>

namespace coil::render {

namespace {

void fadePaint(Paint& paint, float opacity) {
    std::visit(
        [opacity](auto& value) {
            if constexpr (requires { value.stops; }) {
                for (auto& stop : value.stops) {
                    stop.color.a *= opacity;
                }
            } else {
                value.a *= opacity;
            }
        },
        paint);
}

} // namespace

void DrawList::append(DrawCommand command) {
    m_commands.push_back(std::move(command));
}

void DrawList::fade(std::size_t first, float opacity) {
    for (DrawCommand& command : m_commands | std::views::drop(first)) {
        std::visit(
            [opacity](auto& drawn) {
                if constexpr (requires { drawn.paint; }) {
                    fadePaint(drawn.paint, opacity);
                } else if constexpr (requires { drawn.color; }) {
                    drawn.color.a *= opacity;
                } else if constexpr (requires { drawn.view; }) {
                    drawn.view.tint.a *= opacity;
                }
            },
            command);
    }
}

} // namespace coil::render
