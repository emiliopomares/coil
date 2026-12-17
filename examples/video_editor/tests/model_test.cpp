// video_editor: colour grading, histograms, footage and the timeline model.
#include "color_grade.hpp"
#include "footage.hpp"
#include "media.hpp"
#include "timeline.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/widgets/curve.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <vector>

namespace video_editor {
namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;

/// The error `outcome` holds, or nothing when it succeeded.
template <typename T>
std::optional<ErrorCode> codeOf(const Expected<T>& outcome) {
    if (outcome.has_value()) {
        return std::nullopt;
    }
    return outcome.error().code();
}

/// Where clip `id` starts, or -1 when there is no such clip.
double startOf(const Timeline& timeline, ClipId id) {
    const auto found = timeline.find(id);
    return found.has_value() ? found->first.start : -1.0;
}

/// The track clip `id` is on, if any.
std::optional<std::size_t> trackOf(const Timeline& timeline, ClipId id) {
    const auto found = timeline.find(id);
    return found.has_value() ? std::optional{found->second} : std::nullopt;
}

/// Writes `pixel` at column `x` of a one-row `image`.
void put(coil::Image& image, std::size_t x, coil::Pixel pixel) {
    *std::next(image.pixels().begin(), static_cast<std::ptrdiff_t>(x)) = pixel;
}

/// The pixel at column `x` of a one-row `image`.
coil::Pixel at(const coil::Image& image, std::size_t x) {
    return *std::next(image.pixels().begin(), static_cast<std::ptrdiff_t>(x));
}

constexpr float kTolerance = 1e-4F;

void expectNear(Rgb actual, Rgb expected, float tolerance = kTolerance) {
    EXPECT_NEAR(actual.r, expected.r, tolerance);
    EXPECT_NEAR(actual.g, expected.g, tolerance);
    EXPECT_NEAR(actual.b, expected.b, tolerance);
}

TEST(ColorGrade, HslRoundTripsColours) {
    for (const Rgb color :
         {Rgb{.r = 1, .g = 0, .b = 0}, Rgb{.r = 0.2F, .g = 0.6F, .b = 0.9F},
          Rgb{.r = 0.5F, .g = 0.5F, .b = 0.5F}, Rgb{.r = 0.9F, .g = 0.8F, .b = 0.1F},
          Rgb{.r = 0.3F, .g = 0.05F, .b = 0.4F}}) {
        expectNear(toRgb(toHsl(color)), color);
    }
    const Hsl red = toHsl(Rgb{.r = 1, .g = 0, .b = 0});
    EXPECT_FLOAT_EQ(red.hue, 0.0F);
    EXPECT_FLOAT_EQ(red.saturation, 1.0F);
    EXPECT_FLOAT_EQ(red.lightness, 0.5F);
    EXPECT_NEAR(toHsl(Rgb{.r = 1, .g = 0, .b = 0.5F}).hue, 330.0F, 1e-3F)
        << "red highest, blue over green";
}

TEST(ColorGrade, HueRotatesSaturationScalesLightnessMovesTowardsWhiteOrBlack) {
    const Rgb red{.r = 1, .g = 0, .b = 0};
    expectNear(graded(red, Grade{.hue = 120}), Rgb{.r = 0, .g = 1, .b = 0});
    expectNear(graded(red, Grade{.hue = -120}), Rgb{.r = 0, .g = 0, .b = 1});
    expectNear(graded(red, Grade{.saturation = -1}), Rgb{.r = 0.5F, .g = 0.5F, .b = 0.5F});
    const Rgb muted{.r = 0.6F, .g = 0.4F, .b = 0.4F}; // saturation 0.2
    EXPECT_NEAR(toHsl(graded(muted, Grade{.saturation = 1})).saturation, 0.4F, kTolerance);
    expectNear(graded(red, Grade{.lightness = 1}), Rgb{.r = 1, .g = 1, .b = 1});
    expectNear(graded(red, Grade{.lightness = -1}), Rgb{.r = 0, .g = 0, .b = 0});
    EXPECT_NEAR(toHsl(graded(red, Grade{.lightness = 0.5F})).lightness, 0.75F, kTolerance);
    EXPECT_NEAR(toHsl(graded(red, Grade{.lightness = -0.5F})).lightness, 0.25F, kTolerance);
}

TEST(ColorGrade, GradesAreClampedAndANeutralOneCopiesTheImage) {
    EXPECT_EQ(clamped(Grade{.hue = 500, .saturation = -3, .lightness = NAN}),
              (Grade{.hue = 180, .saturation = -1, .lightness = 0}));
    coil::Image image{2, 1};
    put(image, 0, coil::Pixel{.r = 10, .g = 200, .b = 30, .a = 255});
    put(image, 1, coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 128});
    const coil::Image same = applyGrade(image, Grade{}, neutralTone());
    EXPECT_TRUE(std::ranges::equal(same.pixels(), image.pixels()));
    const coil::Image greener = applyGrade(image, Grade{.hue = 120}, neutralTone());
    EXPECT_EQ(at(greener, 1), (coil::Pixel{.r = 0, .g = 255, .b = 0, .a = 128})) << "alpha kept";
}

TEST(ColorGrade, TheToneCurveChangesEveryChannelAfterTheGrade) {
    coil::Image image{1, 1};
    put(image, 0, coil::Pixel{.r = 255, .g = 0, .b = 51, .a = 128});
    const coil::widgets::Curve negative{{{.x = 0.0, .y = 1.0}, {.x = 1.0, .y = 0.0}}};
    EXPECT_EQ(at(applyGrade(image, Grade{}, negative), 0),
              (coil::Pixel{.r = 0, .g = 255, .b = 204, .a = 128}));
    EXPECT_EQ(at(applyGrade(image, Grade{.lightness = -1}, negative), 0),
              (coil::Pixel{.r = 255, .g = 255, .b = 255, .a = 128}))
        << "black first, and then its negative";
}

TEST(ColorGrade, HistogramsCountLevelsPerChannelAndLumaSkippingTransparentPixels) {
    coil::Image image{3, 1};
    put(image, 0, coil::Pixel{.r = 255, .g = 255, .b = 255, .a = 255});
    put(image, 1, coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255});
    put(image, 2, coil::Pixel{.r = 0, .g = 0, .b = 255, .a = 0});
    const Histogram histogram = histogramOf(image);
    EXPECT_EQ(histogram.pixels, 2U);
    EXPECT_EQ(histogram.red.at(255), 2U);
    EXPECT_EQ(histogram.green.at(0), 1U);
    EXPECT_EQ(histogram.green.at(255), 1U);
    EXPECT_EQ(histogram.blue.at(255), 1U) << "the transparent blue pixel is not counted";
    EXPECT_EQ(histogram.luma.at(255), 1U);
    EXPECT_EQ(histogram.luma.at(lumaOf(coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255})), 1U);
    EXPECT_EQ(lumaOf(coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255}), 54) << "0.2126 x 255";
}

TEST(Footage, FramesAreOpaqueRepeatableAndMove) {
    for (const Footage footage :
         {Footage::Sunset, Footage::Ocean, Footage::Forest, Footage::Neon}) {
        const coil::Image first = renderFootage(footage, 1.0, 64, 36);
        ASSERT_EQ(first.width(), 64U);
        EXPECT_TRUE(std::ranges::all_of(first.pixels(), [](coil::Pixel p) { return p.a == 255; }));
        EXPECT_TRUE(
            std::ranges::equal(renderFootage(footage, 1.0, 64, 36).pixels(), first.pixels()));
        EXPECT_FALSE(
            std::ranges::equal(renderFootage(footage, 3.0, 64, 36).pixels(), first.pixels()))
            << titleOf(footage) << " moves";
    }
}

TEST(Footage, AudioHasLoudnessVideoHasNone) {
    EXPECT_FALSE(isVideo(Footage::Music));
    EXPECT_TRUE(isVideo(Footage::Ocean));
    const std::vector<float> music = loudness(Footage::Music, 4.0, 40);
    ASSERT_EQ(music.size(), 40U);
    EXPECT_TRUE(
        std::ranges::all_of(music, [](float level) { return level >= 0.0F && level <= 1.0F; }));
    EXPECT_GT(*std::ranges::max_element(music), 0.5F);
    EXPECT_EQ(loudness(Footage::Music, 4.0, 40), music);
    EXPECT_EQ(loudness(Footage::Ocean, 4.0, 3), (std::vector<float>{0, 0, 0}));
}

TEST(Timeline, TimecodesCountFramesAndSnap) {
    EXPECT_EQ(timecode(0.0), "00:00:00");
    EXPECT_EQ(timecode(3.4), "00:03:12");
    EXPECT_EQ(timecode(75.0), "01:15:00");
    EXPECT_EQ(timecode(-2.0), "00:00:00");
    EXPECT_DOUBLE_EQ(snapToFrame(1.01), 1.0);
    EXPECT_DOUBLE_EQ(snapToFrame(1.02), 1.0 + (1.0 / kFramesPerSecond));
}

TEST(Timeline, ClipsMustFitTheirTrackKindAndNotOverlap) {
    Timeline timeline{10.0};
    const std::size_t video = timeline.addTrack("V1", TrackKind::Video);
    const std::size_t audio = timeline.addTrack("A1", TrackKind::Audio);
    EXPECT_TRUE(timeline.addClip(video, Footage::Ocean, 0.0, 4.0).has_value());
    EXPECT_EQ(codeOf(timeline.addClip(video, Footage::Neon, 3.0, 2.0)), ErrorCode::InvalidArgument)
        << "overlap";
    EXPECT_EQ(codeOf(timeline.addClip(audio, Footage::Neon, 0.0, 2.0)), ErrorCode::InvalidArgument)
        << "video on an audio track";
    EXPECT_EQ(codeOf(timeline.addClip(video, Footage::Neon, 9.0, 2.0)), ErrorCode::InvalidArgument)
        << "past the end";
    EXPECT_EQ(codeOf(timeline.addClip(7, Footage::Neon, 0.0, 1.0)), ErrorCode::InvalidArgument);
    EXPECT_TRUE(timeline.addClip(video, Footage::Neon, 4.0, 2.0).has_value()) << "touching is fine";
    EXPECT_TRUE(timeline.addClip(video, Footage::Sunset, 8.0, 2.0).has_value());
    EXPECT_TRUE(timeline.addClip(video, Footage::Forest, 7.0, 1.0).has_value())
        << "ending where one starts";
}

TEST(Timeline, MovesAreClampedKeepTheirKindAndNeverOverlap) {
    Timeline timeline{10.0};
    const std::size_t top = timeline.addTrack("V2", TrackKind::Video);
    const std::size_t bottom = timeline.addTrack("V1", TrackKind::Video);
    const std::size_t audio = timeline.addTrack("A1", TrackKind::Audio);
    const ClipId a = timeline.addClip(bottom, Footage::Ocean, 0.0, 4.0).value_or(ClipId{});
    const ClipId b = timeline.addClip(bottom, Footage::Forest, 5.0, 3.0).value_or(ClipId{});
    ASSERT_TRUE(timeline.move(a, bottom, -3.0).has_value());
    EXPECT_DOUBLE_EQ(startOf(timeline, a), 0.0) << "clamped to the start";
    ASSERT_TRUE(timeline.move(b, bottom, 9.0).has_value());
    EXPECT_DOUBLE_EQ(startOf(timeline, b), 7.0) << "clamped to end - length";
    EXPECT_EQ(codeOf(timeline.move(a, bottom, 5.0)), ErrorCode::InvalidArgument);
    EXPECT_DOUBLE_EQ(startOf(timeline, a), 0.0) << "unchanged on failure";
    EXPECT_EQ(codeOf(timeline.move(a, audio, 0.0)), ErrorCode::InvalidArgument);
    ASSERT_TRUE(timeline.move(a, top, 6.0).has_value());
    EXPECT_EQ(trackOf(timeline, a), top);
    EXPECT_TRUE(timeline.tracks().at(bottom).clips.size() == 1U);
    EXPECT_EQ(codeOf(timeline.move(ClipId{.value = 99}, top, 0.0)), ErrorCode::NotFound);
}

TEST(Timeline, TheTopmostVideoClipIsShown) {
    const Timeline timeline = demoTimeline();
    ASSERT_EQ(timeline.tracks().size(), 3U);
    const auto footage = [](const Shot& shot) { return shot.clip.footage; };
    const auto offset = [](const Shot& shot) { return shot.offset; };
    EXPECT_EQ(timeline.shotAt(2.0).transform(footage), Footage::Sunset);
    EXPECT_EQ(timeline.shotAt(2.0).transform(offset), 2.0);
    EXPECT_EQ(timeline.shotAt(10.0).transform(footage), Footage::Neon) << "V2 is above V1";
    EXPECT_EQ(timeline.shotAt(10.0).transform(offset), 1.0);
    EXPECT_FALSE(timeline.shotAt(22.0).has_value()) << "nothing after the last clip";
}

// ---- Imported pictures ---------------------------------------------------------------------

TEST(Media, PicturesFitInsideCentredOverBlackAveragingWhatEachPixelCovers) {
    coil::Image wide{4, 1}; // 4:1 into 2 x 2: one row of 2 pixels, the other row black
    put(wide, 0, coil::Pixel{.r = 200, .g = 0, .b = 0, .a = 255});
    put(wide, 1, coil::Pixel{.r = 100, .g = 0, .b = 0, .a = 255});
    put(wide, 2, coil::Pixel{.r = 0, .g = 0, .b = 250, .a = 255});
    put(wide, 3, coil::Pixel{.r = 250, .g = 0, .b = 250, .a = 0}); // transparent: counts as black
    const coil::Image out = fitted(wide, 2, 3);
    ASSERT_EQ(out.width(), 2U);
    ASSERT_EQ(out.height(), 3U);
    constexpr coil::Pixel kBlack{.r = 0, .g = 0, .b = 0, .a = 255};
    EXPECT_EQ(out.pixel(0, 0), kBlack) << "letterbox above";
    EXPECT_EQ(out.pixel(0, 1), (coil::Pixel{.r = 150, .g = 0, .b = 0, .a = 255}));
    EXPECT_EQ(out.pixel(1, 1), (coil::Pixel{.r = 0, .g = 0, .b = 125, .a = 255}));
    EXPECT_EQ(out.pixel(1, 2), kBlack) << "letterbox below";
    coil::Image dot{1, 1};
    put(dot, 0, coil::Pixel{.r = 9, .g = 8, .b = 7, .a = 255});
    const coil::Image grown = fitted(dot, 4, 2); // 2 x 2, one column of black each side
    EXPECT_EQ(grown.pixel(0, 0), kBlack) << "pillarbox left";
    EXPECT_EQ(grown.pixel(1, 1), (coil::Pixel{.r = 9, .g = 8, .b = 7, .a = 255})) << "upscaled";
    EXPECT_EQ(grown.pixel(2, 0), (coil::Pixel{.r = 9, .g = 8, .b = 7, .a = 255}));
    EXPECT_EQ(grown.pixel(3, 0), kBlack) << "pillarbox right";
    EXPECT_TRUE(std::ranges::all_of(fitted(coil::Image{}, 2, 2).pixels(),
                                    [&](coil::Pixel pixel) { return pixel == kBlack; }));
}

TEST(Media, APicturesPaletteIsTheAverageOfEachHalf) {
    coil::Image image{4, 1};
    put(image, 0, coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255});
    put(image, 1, coil::Pixel{.r = 0, .g = 255, .b = 0, .a = 0}); // transparent: ignored
    put(image, 2, coil::Pixel{.r = 0, .g = 0, .b = 255, .a = 255});
    put(image, 3, coil::Pixel{.r = 0, .g = 255, .b = 255, .a = 255});
    const auto palette = paletteOf(image);
    EXPECT_EQ(palette.at(0), (coil::render::Color{.r = 1, .g = 0, .b = 0, .a = 1}));
    EXPECT_EQ(palette.at(1), (coil::render::Color{.r = 0, .g = 0.5F, .b = 1, .a = 1}));
}

TEST(Media, PathsAreNamedByTheirLastPartAndPngsByTheirExtension) {
    EXPECT_EQ(fileNameOf("/Users/me/Pictures/beach.png"), "beach.png");
    EXPECT_EQ(fileNameOf("C:\\photos\\Dog.PNG"), "Dog.PNG");
    EXPECT_EQ(fileNameOf("plain"), "plain");
    EXPECT_TRUE(isPng("/a/beach.png"));
    EXPECT_TRUE(isPng("Dog.PNG"));
    EXPECT_FALSE(isPng("photo.jpg"));
    EXPECT_FALSE(isPng(".png"));
    EXPECT_FALSE(isPng("png"));
}

TEST(Media, TheBinKeepsFittedPicturesThatNameAndColourTheirClips) {
    MediaBin media;
    coil::Image red{2, 2};
    std::ranges::fill(red.pixels(), coil::Pixel{.r = 255, .g = 0, .b = 0, .a = 255});
    const StillId first = media.add("red.png", red, {.width = 4, .height = 2});
    const StillId second = media.add("again.png", red, {.width = 4, .height = 2});
    EXPECT_NE(first, second);
    EXPECT_NE(first, StillId{});
    const Still* still = media.find(first);
    ASSERT_NE(still, nullptr);
    EXPECT_EQ(still->name, "red.png");
    EXPECT_EQ(still->frame, fitted(red, 4, 2));
    EXPECT_EQ(media.find(StillId{.value = 99}), nullptr);
    const Clip clip{.id = {}, .footage = Footage::Still, .still = first, .start = 0, .length = 1};
    EXPECT_EQ(titleOf(clip, media), "red.png");
    EXPECT_EQ(paletteOf(clip, media).at(0), (coil::render::Color{.r = 1, .g = 0, .b = 0, .a = 1}));
    const Clip ocean{.id = {}, .footage = Footage::Ocean, .still = {}, .start = 0, .length = 1};
    EXPECT_EQ(titleOf(ocean, media), "Ocean");
    EXPECT_EQ(paletteOf(ocean, media), paletteOf(Footage::Ocean));
}

TEST(Timeline, StillClipsKeepTheirPicture) {
    Timeline timeline{10.0};
    const std::size_t video = timeline.addTrack("V1", TrackKind::Video);
    const ClipId id =
        timeline.addClip(video, Footage::Still, 1.0, 2.0, StillId{.value = 7}).value_or(ClipId{});
    EXPECT_EQ(timeline.shotAt(1.5).transform([](const Shot& shot) { return shot.clip.still; }),
              StillId{.value = 7});
    EXPECT_NE(id, ClipId{});
}

} // namespace
} // namespace video_editor
