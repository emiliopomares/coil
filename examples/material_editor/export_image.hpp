#pragma once

#include "document.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/core/command_router.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/tasks/task_scheduler.hpp>

#include <cstdint>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

namespace material_editor {

/// Writes a picture to a file, on any thread.
using ImageWriter = std::function<coil::foundation::Expected<void>(const std::string& path,
                                                                   const coil::Image& image)>;

/// The command that writes node `node`'s picture, `side` x `side` pixels, to the file `path` (its
/// arguments, by name).
inline constexpr std::string_view kExportCommand = "material.export";

/// The side of an exported picture, in pixels.
inline constexpr std::uint32_t kExportSide = 2048;

/// Node `id`'s picture as its preview shows it, but `side` x `side` pixels. Computes only the nodes
/// that feed it, and keeps no more of them than it needs. Tells `report` how far it is, 0 to 1.
/// Fails with NotFound if there is no such node and Cancelled if `stop` asks it to.
[[nodiscard]] coil::foundation::Expected<coil::Image>
renderPicture(const MaterialGraph& graph, const ImageLibrary& library, NodeId id,
              std::uint32_t side, const std::stop_token& stop,
              const std::function<void(double)>& report);

/// What runs kExportCommand: it takes `document` as it is then, and does the rest on `background`,
/// where `write` is called too. Borrows both, which must outlive the handler.
[[nodiscard]] coil::core::CommandHandler
exportHandler(const Document& document, coil::tasks::TaskScheduler& background, ImageWriter write);

} // namespace material_editor
