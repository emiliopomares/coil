#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/image_spng/png.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <span>

namespace {

using coil::ErrorCode;
using coil::Image;
using coil::Pixel;
using coil::image_spng::decodePng;
using coil::image_spng::encodePng;
using coil::image_spng::loadPngFile;
using coil::image_spng::savePngFile;

// Written by Python's zlib + struct: 3x2 RGBA8, a 2x1 8-bit grayscale and a 2x1 palette image
// with a tRNS chunk (index 0 yellow opaque, index 1 black fully transparent).
constexpr std::array<std::uint8_t, 87> kRgba3x2{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44,
    0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x9D,
    0x74, 0x66, 0x1A, 0x00, 0x00, 0x00, 0x1E, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8,
    0xCF, 0xC0, 0xF0, 0x1F, 0x08, 0x1B, 0x40, 0x14, 0x03, 0x97, 0x88, 0xDC, 0x7F, 0x0D, 0x23,
    0x9B, 0xFF, 0x6E, 0x01, 0x51, 0x5C, 0x00, 0x72, 0x06, 0x08, 0x47, 0xCC, 0x3E, 0x95, 0x18,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
constexpr std::array<std::uint8_t, 68> kGray2x1{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00, 0x00,
    0x00, 0xD1, 0x49, 0x20, 0x56, 0x00, 0x00, 0x00, 0x0B, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9C, 0x63, 0x60, 0x38, 0x01, 0x00, 0x00, 0xCB, 0x00, 0xC9, 0x69, 0xC8, 0xC3, 0x6C,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
constexpr std::array<std::uint8_t, 100> kPalette2x1{
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44,
    0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x03, 0x00, 0x00, 0x00, 0xC3,
    0xFC, 0x8F, 0xB8, 0x00, 0x00, 0x00, 0x06, 0x50, 0x4C, 0x54, 0x45, 0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x00, 0x8B, 0xC7, 0xD5, 0x8F, 0x00, 0x00, 0x00, 0x02, 0x74, 0x52, 0x4E, 0x53, 0xFF,
    0x00, 0xE5, 0xB7, 0x30, 0x4A, 0x00, 0x00, 0x00, 0x0B, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C,
    0x63, 0x60, 0x60, 0x04, 0x00, 0x00, 0x04, 0x00, 0x02, 0xBF, 0x7A, 0x3F, 0x4A, 0x00, 0x00,
    0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};

template <std::size_t N>
[[nodiscard]] std::span<const std::byte> bytesOf(const std::array<std::uint8_t, N>& data) {
    return std::as_bytes(std::span(data));
}

[[nodiscard]] Pixel at(const Image& image, std::uint32_t x, std::uint32_t y) {
    return image.pixel(x, y).value_or(Pixel{.r = 1, .g = 2, .b = 3, .a = 4});
}

TEST(Png, DecodesRgbaWithStraightAlphaTopRowFirst) {
    const auto image = decodePng(bytesOf(kRgba3x2));
    ASSERT_TRUE(image.has_value()) << image.error().message();
    EXPECT_EQ(image->width(), 3U);
    EXPECT_EQ(image->height(), 2U);
    EXPECT_EQ(at(*image, 0, 0), (Pixel{255, 0, 0, 255}));
    EXPECT_EQ(at(*image, 1, 0), (Pixel{0, 255, 0, 128}));
    EXPECT_EQ(at(*image, 2, 0), (Pixel{0, 0, 255, 0}));
    EXPECT_EQ(at(*image, 0, 1), (Pixel{10, 20, 30, 255}));
    EXPECT_EQ(at(*image, 1, 1), (Pixel{40, 50, 60, 255}));
    EXPECT_EQ(at(*image, 2, 1), (Pixel{70, 80, 90, 10}));
}

TEST(Png, ExpandsGrayscaleToOpaqueRgba) {
    const auto image = decodePng(bytesOf(kGray2x1));
    ASSERT_TRUE(image.has_value()) << image.error().message();
    EXPECT_EQ(at(*image, 0, 0), (Pixel{0, 0, 0, 255}));
    EXPECT_EQ(at(*image, 1, 0), (Pixel{200, 200, 200, 255}));
}

TEST(Png, AppliesThePaletteAndItsTransparency) {
    const auto image = decodePng(bytesOf(kPalette2x1));
    ASSERT_TRUE(image.has_value()) << image.error().message();
    EXPECT_EQ(at(*image, 0, 0), (Pixel{255, 255, 0, 255}));
    EXPECT_EQ(at(*image, 1, 0), (Pixel{0, 0, 0, 0}));
}

TEST(Png, RejectsEmptyCorruptAndTruncatedData) {
    EXPECT_EQ(decodePng({}).error().code(), ErrorCode::InvalidArgument);

    std::array<std::uint8_t, kRgba3x2.size()> badSignature = kRgba3x2;
    badSignature.front() = 0;
    EXPECT_EQ(decodePng(bytesOf(badSignature)).error().code(), ErrorCode::InvalidArgument);

    std::array<std::uint8_t, kRgba3x2.size()> badCrc = kRgba3x2;
    badCrc.at(29) ^= 0xFFU; // first byte of the IHDR CRC
    EXPECT_EQ(decodePng(bytesOf(badCrc)).error().code(), ErrorCode::InvalidArgument);

    const auto truncated = bytesOf(kRgba3x2).first(50); // cut inside the IDAT chunk
    EXPECT_EQ(decodePng(truncated).error().code(), ErrorCode::InvalidArgument);
}

/// The PNG chunk CRC (CRC-32, polynomial 0xEDB88320) over a chunk's type and data.
[[nodiscard]] std::uint32_t crc32(std::span<const std::uint8_t> data) {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const std::uint8_t byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1U) != 0U ? (crc >> 1U) ^ 0xEDB88320U : crc >> 1U;
        }
    }
    return ~crc;
}

TEST(Png, RejectsImagesLargerThanTheLimit) {
    // Width 65536 > kMaxPngSide, with a valid IHDR CRC so only the limit can reject it.
    std::array<std::uint8_t, kGray2x1.size()> huge = kGray2x1;
    huge.at(17) = 0x01;
    huge.at(18) = 0x00;
    huge.at(19) = 0x00;
    const std::uint32_t crc = crc32(std::span(huge).subspan(12, 17)); // "IHDR" + 13 data bytes
    huge.at(29) = static_cast<std::uint8_t>(crc >> 24U);
    huge.at(30) = static_cast<std::uint8_t>(crc >> 16U);
    huge.at(31) = static_cast<std::uint8_t>(crc >> 8U);
    huge.at(32) = static_cast<std::uint8_t>(crc);
    EXPECT_EQ(decodePng(bytesOf(huge)).error().code(), ErrorCode::InvalidArgument);

    // The same rewrite at width 2 reproduces the original bytes: the CRC helper is right.
    std::array<std::uint8_t, kGray2x1.size()> same = huge;
    same.at(17) = 0x00;
    same.at(19) = 0x02;
    const std::uint32_t original = crc32(std::span(same).subspan(12, 17));
    same.at(29) = static_cast<std::uint8_t>(original >> 24U);
    same.at(30) = static_cast<std::uint8_t>(original >> 16U);
    same.at(31) = static_cast<std::uint8_t>(original >> 8U);
    same.at(32) = static_cast<std::uint8_t>(original);
    EXPECT_EQ(same, kGray2x1);
}

TEST(Png, LoadsAFileAndReportsMissingOnes) {
    const std::filesystem::path data{COIL_IMAGE_SPNG_TEST_DATA};
    const auto image = loadPngFile(data / "rgba3x2.png");
    ASSERT_TRUE(image.has_value()) << image.error().message();
    EXPECT_EQ(*image, decodePng(bytesOf(kRgba3x2)).value_or(Image{}));

    EXPECT_EQ(loadPngFile(data / "missing.png").error().code(), ErrorCode::NotFound);
    EXPECT_EQ(loadPngFile(data).error().code(), ErrorCode::NotFound); // a directory
}

TEST(Png, EncodingKeepsEveryPixel) {
    Image image{3, 2};
    std::uint8_t next = 0;
    for (Pixel& pixel : image.pixels()) {
        pixel = {.r = next, .g = 200, .b = 7, .a = static_cast<std::uint8_t>(next * 50U)};
        ++next;
    }
    const auto png = encodePng(image);
    ASSERT_TRUE(png.has_value()) << png.error().message();
    EXPECT_EQ(decodePng(*png).value_or(Image{}), image);
    EXPECT_EQ(encodePng(Image{}).error().code(), ErrorCode::InvalidArgument);
}

TEST(Png, SavesAFileAndReportsWhenItCannot) {
    const std::filesystem::path folder =
        std::filesystem::path{testing::TempDir()} / "coil_png_test";
    std::filesystem::create_directories(folder);
    const std::filesystem::path path = folder / "saved.png";
    const Image image = decodePng(bytesOf(kRgba3x2)).value_or(Image{});
    EXPECT_TRUE(savePngFile(path, Image{2, 2}).has_value());
    EXPECT_TRUE(savePngFile(path, image).has_value()) << "in place of the other";
    EXPECT_EQ(loadPngFile(path).value_or(Image{}), image);
    EXPECT_EQ(std::ranges::distance(std::filesystem::directory_iterator{folder}), 1)
        << "the draft is gone";
    EXPECT_EQ(savePngFile(folder / "missing" / "a.png", image).error().code(),
              ErrorCode::Unavailable);
    std::filesystem::remove_all(folder);
}

} // namespace
