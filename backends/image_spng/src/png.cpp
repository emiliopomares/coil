#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/image_spng/png.hpp>

#include <spng.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace coil::image_spng {
namespace {

static_assert(sizeof(foundation::Pixel) == 4, "decoding writes RGBA8 straight into Image pixels");

/// Caps the memory a hostile file can make libspng allocate for ancillary chunks.
constexpr std::size_t kMaxChunkBytes = std::size_t{64} * 1024 * 1024;

struct ContextDeleter {
    void operator()(spng_ctx* context) const noexcept { spng_ctx_free(context); }
};

using ContextPtr = std::unique_ptr<spng_ctx, ContextDeleter>;

[[nodiscard]] std::unexpected<foundation::Error> invalidPng(const char* what, int code) {
    return foundation::makeUnexpected(foundation::ErrorCode::InvalidArgument,
                                      std::format("{}: {}", what, spng_strerror(code)));
}

} // namespace

foundation::Expected<foundation::Image> decodePng(std::span<const std::byte> bytes) {
    if (bytes.empty()) {
        return foundation::makeUnexpected(foundation::ErrorCode::InvalidArgument, "no PNG data");
    }
    const ContextPtr context{spng_ctx_new(0)};
    if (context == nullptr) {
        return foundation::makeUnexpected(foundation::ErrorCode::Internal,
                                          "libspng could not create a decoder");
    }
    if (const int rc = spng_set_image_limits(context.get(), kMaxPngSide, kMaxPngSide); rc != 0) {
        return foundation::makeUnexpected(foundation::ErrorCode::Internal,
                                          std::format("libspng limits: {}", spng_strerror(rc)));
    }
    if (const int rc = spng_set_chunk_limits(context.get(), kMaxChunkBytes, kMaxChunkBytes);
        rc != 0) {
        return foundation::makeUnexpected(foundation::ErrorCode::Internal,
                                          std::format("libspng limits: {}", spng_strerror(rc)));
    }
    if (const int rc = spng_set_png_buffer(context.get(), bytes.data(), bytes.size()); rc != 0) {
        return invalidPng("PNG data", rc);
    }
    spng_ihdr header{};
    if (const int rc = spng_get_ihdr(context.get(), &header); rc != 0) {
        return invalidPng("PNG header", rc);
    }
    std::size_t size = 0;
    if (const int rc = spng_decoded_image_size(context.get(), SPNG_FMT_RGBA8, &size); rc != 0) {
        return invalidPng("PNG size", rc);
    }
    foundation::Image image(header.width, header.height);
    const std::span<foundation::Pixel> pixels = image.pixels();
    if (size != pixels.size_bytes()) {
        return foundation::makeUnexpected(foundation::ErrorCode::Internal,
                                          "libspng reported an unexpected decoded size");
    }
    if (const int rc =
            spng_decode_image(context.get(), pixels.data(), size, SPNG_FMT_RGBA8, SPNG_DECODE_TRNS);
        rc != 0) {
        return invalidPng("PNG pixels", rc);
    }
    return image;
}

foundation::Expected<foundation::Image> loadPngFile(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return foundation::makeUnexpected(foundation::ErrorCode::NotFound,
                                          std::format("no PNG file at {}", path.string()));
    }
    std::ifstream file(path, std::ios::binary);
    std::vector<char> contents{std::istreambuf_iterator<char>(file),
                               std::istreambuf_iterator<char>()};
    if (!file.good() && !file.eof()) {
        return foundation::makeUnexpected(foundation::ErrorCode::Unavailable,
                                          std::format("cannot read {}", path.string()));
    }
    return decodePng(std::as_bytes(std::span<const char>(contents)));
}

} // namespace coil::image_spng
