#include "material_file.hpp"

#include "image_library.hpp"
#include "material_graph.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <istream>
#include <iterator>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace material_editor {

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::makeUnexpected;

constexpr std::string_view kHeader = "coil-material 1";

struct KindName {
    NodeKind kind;
    std::string_view name;
};

/// How files name the kinds; never change one, or older files stop opening.
constexpr std::array kKindNames{
    KindName{.kind = NodeKind::Image, .name = "image"},
    KindName{.kind = NodeKind::Color, .name = "color"},
    KindName{.kind = NodeKind::Checker, .name = "checker"},
    KindName{.kind = NodeKind::Noise, .name = "noise"},
    KindName{.kind = NodeKind::Gradient, .name = "gradient"},
    KindName{.kind = NodeKind::Add, .name = "add"},
    KindName{.kind = NodeKind::Multiply, .name = "multiply"},
    KindName{.kind = NodeKind::Mix, .name = "mix"},
    KindName{.kind = NodeKind::Invert, .name = "invert"},
    KindName{.kind = NodeKind::Levels, .name = "levels"},
    KindName{.kind = NodeKind::Coordinates, .name = "coordinates"},
    KindName{.kind = NodeKind::TileOffset, .name = "tile-offset"},
    KindName{.kind = NodeKind::Rotate, .name = "rotate"},
    KindName{.kind = NodeKind::Warp, .name = "warp"},
    KindName{.kind = NodeKind::Material, .name = "material"},
};
static_assert(kKindNames.size() == kNodeKinds.size());

/// `path` from `folder` on, if it is in it.
std::string_view relativeTo(std::string_view folder, std::string_view path) {
    const bool inside = !folder.empty() && path.size() > folder.size() + 1 &&
                        path.starts_with(folder) && path.at(folder.size()) == '/';
    return inside ? path.substr(folder.size() + 1) : path;
}

bool isAbsolute(std::string_view path) {
    return path.starts_with('/') || path.starts_with('\\') || path.substr(0, 2).ends_with(':');
}

/// Reads the lines after the first into a graph.
class Reader {
public:
    Reader(std::string_view folder, const std::function<ImageId(const std::string&)>& picture)
        : m_folder{folder}
        , m_picture{&picture} {}

    /// Returns whether the line made sense.
    [[nodiscard]] bool line(const std::string& text) {
        std::istringstream words{text};
        words.imbue(std::locale::classic());
        std::string what;
        words >> what;
        if (what == "node") {
            return node(words);
        }
        return what == "link" && link(words);
    }

    [[nodiscard]] MaterialGraph take() { return std::move(m_graph); }

private:
    [[nodiscard]] bool node(std::istringstream& words) {
        NodeId id = 0;
        std::string name;
        coil::foundation::Point at;
        if (!(words >> id >> name >> at.x >> at.y) || m_ids.contains(id)) {
            return false;
        }
        const auto* const kind = std::ranges::find(kKindNames, name, &KindName::name);
        if (kind == kKindNames.end() || !std::isfinite(at.x) || !std::isfinite(at.y)) {
            return false;
        }
        const NodeId added = m_graph.add(kind->kind, at);
        m_ids.emplace(id, added);
        const std::size_t count = nodeSpec(kind->kind).params.size();
        for (std::size_t index = 0; index < count; ++index) {
            float value = 0.0F;
            if (!(words >> value) || !m_graph.setParam(added, index, value)) {
                return false;
            }
        }
        std::string path;
        std::getline(words >> std::ws, path);
        if (kind->kind != NodeKind::Image) {
            return path.empty();
        }
        if (!path.empty()) {
            m_graph.setImage(added, (*m_picture)(isAbsolute(path) || m_folder.empty()
                                                     ? path
                                                     : std::format("{}/{}", m_folder, path)));
        }
        return true;
    }

    [[nodiscard]] bool link(std::istringstream& words) {
        NodeId from = 0;
        NodeId to = 0;
        std::size_t inlet = 0;
        if (!(words >> from >> to >> inlet) || !m_ids.contains(from) || !m_ids.contains(to)) {
            return false;
        }
        return m_graph.connect(m_ids.at(from), m_ids.at(to), inlet) == Connection::Made;
    }

    std::string m_folder;
    const std::function<ImageId(const std::string&)>* m_picture;
    MaterialGraph m_graph;
    std::map<NodeId, NodeId> m_ids; ///< The graph's ids by the file's.
};

} // namespace

std::string_view folderOf(std::string_view path) {
    const std::size_t end = path.find_last_of("/\\");
    return path.substr(0, end == std::string_view::npos ? 0 : end);
}

Expected<std::string> writeMaterial(const MaterialGraph& graph, const ImageLibrary& library,
                                    std::string_view folder) {
    std::string text{kHeader};
    text += '\n';
    for (const Node& node : graph.nodes()) {
        const auto* const kind = std::ranges::find(kKindNames, node.kind, &KindName::kind);
        // The shortest text that reads back as the same number.
        std::format_to(std::back_inserter(text), "node {} {} {} {}", node.id, kind->name,
                       node.position.x, node.position.y);
        for (const float param : node.params) {
            std::format_to(std::back_inserter(text), " {}", param);
        }
        if (const Picture* const picture = library.find(node.image)) {
            if (picture->path.contains('\n')) {
                return makeUnexpected(ErrorCode::InvalidArgument,
                                      "the path of a picture has a line break");
            }
            std::format_to(std::back_inserter(text), " {}", relativeTo(folder, picture->path));
        }
        text += '\n';
    }
    for (const Link& link : graph.links()) {
        std::format_to(std::back_inserter(text), "link {} {} {}\n", link.from, link.to, link.inlet);
    }
    return text;
}

Expected<MaterialGraph>
readMaterial(std::string_view text, std::string_view folder,
             const std::function<ImageId(const std::string& path)>& picture) {
    std::istringstream lines{std::string{text}};
    std::string line;
    const auto next = [&lines, &line] {
        const bool read = static_cast<bool>(std::getline(lines, line));
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        return read;
    };
    if (!next() || line != kHeader) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              "not a material, or one from a newer version");
    }
    Reader reader{folder, picture};
    for (int number = 2; next(); ++number) {
        if (!line.empty() && !reader.line(line)) {
            return makeUnexpected(ErrorCode::InvalidArgument,
                                  std::format("line {} makes no sense", number));
        }
    }
    return reader.take();
}

} // namespace material_editor
