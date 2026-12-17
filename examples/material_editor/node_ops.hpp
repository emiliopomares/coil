#pragma once

#include "image_library.hpp"
#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace material_editor {

/// The value of one inlet at every texel: what is connected, or the same value everywhere.
struct Input {
    const Texture* texture = nullptr; ///< Null: `fallback` everywhere.
    Texel fallback;

    [[nodiscard]] Texel at(std::uint32_t x, std::uint32_t y) const {
        return texture != nullptr ? texture->at(x, y) : fallback;
    }

    [[nodiscard]] Texel sample(float u, float v) const {
        return texture != nullptr ? texture->sample(u, v) : fallback;
    }
};

/// The plain UV coordinates: u grows to the right and v downwards, 0 to 1, at texel centres.
[[nodiscard]] Texture coordinates(std::uint32_t side);

/// What goes into each inlet of `node`: the texture that `outputOf` has for the node it is wired
/// to, `plain` for a Uv inlet without a wire, or else the inlet's own value.
[[nodiscard]] std::vector<Input> inputsOf(const Node& node, const MaterialGraph& graph,
                                          const Texture& plain,
                                          const std::function<const Texture*(NodeId)>& outputOf);

/// The picture that an Image node shows; nullptr if it has none, or for any other node.
[[nodiscard]] const Pyramid* pyramidOf(const Node& node, const ImageLibrary& library) noexcept;

/// The `side` x `side` output of `node`, given one Input per inlet (a Uv inlet always has a
/// texture) and, for an Image node, its picture (nullptr: none yet, which gives black).
/// Precondition: `node` has an outlet.
[[nodiscard]] Texture evaluate(const Node& node, const std::vector<Input>& inputs,
                               const Pyramid* picture, std::uint32_t side);

/// The Material `node` with `inputs` as a lit sphere, `side` x `side` pixels, transparent around
/// it. Textures wrap once across the visible half.
[[nodiscard]] coil::Image renderMaterial(const Node& node, const std::vector<Input>& inputs,
                                         std::uint32_t side);

/// A UV texture as a picture: u in red, v in green, each repeating from 0 to 1.
[[nodiscard]] coil::Image uvImage(const Texture& texture);

/// The `output` of `node`, which has an outlet, as a picture.
[[nodiscard]] coil::Image pictureOf(const Node& node, const Texture& output);

} // namespace material_editor
