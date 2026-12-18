#include "video_editor_app.hpp"

#include "color_grade.hpp"
#include "footage.hpp"
#include "grade_slider.hpp"
#include "histogram_view.hpp"
#include "media.hpp"
#include "preview_view.hpp"
#include "theme.hpp"
#include "timeline.hpp"
#include "timeline_view.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/curve.hpp>
#include <coil/widgets/curve_editor.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/splitter.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "video_editor: <Code>[: <message>]" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("video_editor: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

/// The root: fills the window; its one child (the splitters) covers it.
class Background final : public coil::core::Widget {
public:
    explicit Background(coil::core::UiContext& context)
        : Widget(context) {}

protected:
    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), theme::kWindow);
    }
};

/// A panel stacking its children top to bottom inside `padding`, `gap` apart: each child gets its
/// fixed height, except the one added with height 0, which gets what is left. An optional title is
/// drawn above the first child. Children may be centred horizontally at their measured width.
class Column final : public coil::core::Widget {
public:
    Column(coil::core::UiContext& context, const TextCache& text, std::string title, float padding,
           float gap)
        : Widget(context)
        , m_text(&text)
        , m_title(std::move(title))
        , m_padding(padding)
        , m_gap(gap) {}

    /// Appends `child` with `height` (0: the rest); returns it.
    template <typename W>
    W& add(std::unique_ptr<W> child, float height) {
        m_heights.push_back(height);
        return addChild(std::move(child));
    }

protected:
    [[nodiscard]] Size measureContent(const coil::layout::BoxConstraints& constraints) override {
        return constraints.constrain(
            Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 300.0F,
                 .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 300.0F});
    }

    void arrangeContent(Rect content) override {
        float top = content.top() + m_padding + titleHeight();
        const float width = std::max(0.0F, content.size.width - (2.0F * m_padding));
        float fixed = 0.0F;
        for (const float height : m_heights) {
            fixed += height;
        }
        const float gaps =
            m_gap * static_cast<float>(std::max<std::size_t>(m_heights.size(), 1) - 1);
        const float rest = std::max(0.0F, content.bottom() - m_padding - top - fixed - gaps);
        for (std::size_t index = 0; index < childCount(); ++index) {
            const float height = m_heights.at(index) > 0.0F ? m_heights.at(index) : rest;
            const Rect slot{.origin = {.x = content.left() + m_padding, .y = top},
                            .size = {.width = width, .height = height}};
            coil::core::Widget& child = childAt(index);
            static_cast<void>(child.measure(coil::layout::BoxConstraints::tight(slot.size).value_or(
                coil::layout::BoxConstraints{})));
            child.arrange(slot);
            top += height + m_gap;
        }
    }

    void paint(coil::render::Painter& painter) const override {
        painter.fillRect(bounds(), theme::kPanel);
        if (m_title.empty()) {
            return;
        }
        if (const coil::render::MeasuredText* title = m_text->text(m_title)) {
            const Rect area = contentBounds();
            painter.drawGlyphRun(
                Point{.x = area.left() + m_padding, .y = area.top() + m_padding + title->baseline},
                title->run, theme::kText);
        }
    }

private:
    [[nodiscard]] float titleHeight() const {
        if (m_title.empty()) {
            return 0.0F;
        }
        const coil::render::MeasuredText* title = m_text->text(m_title);
        return title != nullptr ? title->size.height + m_gap : 0.0F;
    }

    const TextCache* m_text;
    std::string m_title;
    float m_padding;
    float m_gap;
    std::vector<float> m_heights;
};

/// Children side by side at their measured sizes, `gap` apart, centred in the content.
class CentredRow final : public coil::core::Widget {
public:
    CentredRow(coil::core::UiContext& context, float gap)
        : Widget(context)
        , m_gap(gap) {}

protected:
    [[nodiscard]] Size measureContent(const coil::layout::BoxConstraints& constraints) override {
        return constraints.constrain(
            Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 200.0F,
                 .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 40.0F});
    }

    void arrangeContent(Rect content) override {
        float total = 0.0F;
        std::vector<Size> sizes;
        for (std::size_t index = 0; index < childCount(); ++index) {
            sizes.push_back(childAt(index).measure(coil::layout::BoxConstraints::loose(content.size)
                                                       .value_or(coil::layout::BoxConstraints{})));
            total += sizes.back().width;
        }
        total += m_gap * static_cast<float>(std::max<std::size_t>(sizes.size(), 1) - 1);
        float left = content.left() + ((content.size.width - total) / 2.0F);
        for (std::size_t index = 0; index < childCount(); ++index) {
            const Size size = sizes.at(index);
            childAt(index).arrange(
                Rect{.origin = {.x = left,
                                .y = content.top() + ((content.size.height - size.height) / 2.0F)},
                     .size = size});
            left += size.width + m_gap;
        }
    }

private:
    float m_gap;
};

/// The views the editor keeps up to date.
struct Views {
    PreviewView* preview = nullptr;
    ClipTimeline* timeline = nullptr;
    HistogramView* histogram = nullptr;
    coil::widgets::CurveEditor* tone = nullptr;
    ModeSwitch* mode = nullptr;
    IconButton* play = nullptr;
    std::array<GradeSlider*, 3> sliders{};
};

/// The editor's state and what follows from it: the frame at the playhead, graded, in the preview
/// surface; its histogram; playback.
class Editor {
public:
    Editor(Timeline& timeline, MediaBin& media, const ImageLoader& loadImage, Views views,
           coil::render::RenderBackend& renderer, coil::render::SurfaceId surface,
           coil::platform::FrameScheduler& scheduler, const coil::platform::Clock& clock,
           std::ostream& log, std::optional<coil::Error>& failure)
        : m_timeline(&timeline)
        , m_media(&media)
        , m_loadImage(&loadImage)
        , m_views(views)
        , m_renderer(&renderer)
        , m_surface(surface)
        , m_scheduler(&scheduler)
        , m_clock(&clock)
        , m_log(&log)
        , m_failure(&failure) {}

    /// Wires the views' callbacks to the editor.
    void connect() {
        m_views.timeline->setOnScrub([this](double seconds) {
            pause();
            show(seconds);
            line(std::format("playhead: {}", timecode(seconds)));
        });
        m_views.timeline->setOnSelect([this](std::optional<ClipId> clip) {
            if (!clip) {
                line("selection cleared");
                return;
            }
            if (const auto found = m_timeline->find(*clip)) {
                line(std::format("selected: {}", titleOf(found->first, *m_media)));
            }
        });
        m_views.timeline->setOnClipMoving([this](ClipId /*clip*/) { refresh(); });
        m_views.timeline->setOnFilesDropped(
            [this](const std::vector<std::string>& paths, std::optional<std::size_t> lane,
                   double seconds) { importStills(paths, lane, seconds); });
        m_views.timeline->setOnClipMoved([this](ClipId clip) {
            if (const auto found = m_timeline->find(clip)) {
                line(std::format("moved: {} to {} on {}", titleOf(found->first, *m_media),
                                 timecode(found->first.start),
                                 m_timeline->tracks().at(found->second).name));
            }
        });
        m_views.mode->setOnChanged([this](std::size_t index) {
            const HistogramMode mode = index == 0 ? HistogramMode::Compound : HistogramMode::Rgb;
            m_views.histogram->setMode(mode);
            line(std::format("histogram: {}", nameOf(mode)));
        });
        m_views.tone->setOnChange([this](const coil::widgets::Curve& /*curve*/) { refresh(); });
        m_views.tone->setOnCommit([this](const coil::widgets::Curve& curve) {
            line(std::format("tone curve: {} points", curve.keys().size()));
        });
        for (GradeSlider* slider : m_views.sliders) {
            slider->setOnChanged([this, slider](float value) {
                switch (slider->channel()) {
                case GradeChannel::Hue:
                    m_grade.hue = value;
                    break;
                case GradeChannel::Saturation:
                    m_grade.saturation = value;
                    break;
                case GradeChannel::Lightness:
                    m_grade.lightness = value;
                    break;
                }
                refresh();
                std::string name{nameOf(slider->channel())};
                std::ranges::transform(name, name.begin(), [](char c) {
                    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                });
                line(std::format("{}: {}", name, slider->valueText()));
            });
        }
    }

    void resetGrade() {
        m_grade = Grade{};
        for (GradeSlider* slider : m_views.sliders) {
            slider->setValue(0.0F);
        }
        m_views.tone->setCurve(neutralTone());
        refresh();
        line("grade reset");
    }

    void togglePlay() {
        if (m_playing) {
            pause();
            return;
        }
        if (m_views.timeline->playhead() >= m_timeline->duration()) {
            show(0.0);
        }
        m_playing = true;
        m_last = m_clock->now();
        m_continuous.emplace(m_scheduler->requestContinuous());
        m_views.play->setIcon(Icon::Pause);
        line("playing");
    }

    void pause() {
        if (!m_playing) {
            return;
        }
        m_playing = false;
        m_continuous.reset();
        m_views.play->setIcon(Icon::Play);
        line(std::format("paused at {}", timecode(m_views.timeline->playhead())));
    }

    void jumpTo(double seconds) {
        pause();
        show(seconds);
        line(std::format("playhead: {}", timecode(m_views.timeline->playhead())));
    }

    /// Advances playback by the time since the last tick; stops at the end.
    void tick() {
        if (!m_playing) {
            return;
        }
        const coil::platform::Clock::TimePoint now = m_clock->now();
        const double elapsed = std::chrono::duration<double>(now - m_last).count();
        m_last = now;
        const double next = m_views.timeline->playhead() + elapsed;
        if (next >= m_timeline->duration()) {
            show(m_timeline->duration());
            pause();
            return;
        }
        show(next);
    }

    /// Moves the playhead and shows the frame there.
    void show(double seconds) {
        m_views.timeline->setPlayhead(seconds);
        refresh();
    }

    /// Imports the PNG pictures among `paths` as clips of kStillLength seconds on video track
    /// `lane`, one after another from `seconds` (snapped to a frame). Logs each file's outcome.
    void importStills(const std::vector<std::string>& paths, std::optional<std::size_t> lane,
                      double seconds) {
        if (!lane || m_timeline->tracks().at(*lane).kind != TrackKind::Video) {
            line("not imported: drop pictures on a video track");
            return;
        }
        const std::string& track = m_timeline->tracks().at(*lane).name;
        const double last = m_timeline->duration() - kStillLength;
        double start = std::clamp(snapToFrame(seconds), 0.0, last);
        for (const std::string& path : paths) {
            const std::string name{fileNameOf(path)};
            if (!isPng(path)) {
                line(std::format("not imported: {} is not a PNG picture", name));
                continue;
            }
            Expected<coil::Image> image = (*m_loadImage)(path);
            if (!image) {
                line(std::format("not imported: {}: {}", name, image.error()));
                continue;
            }
            const StillId still = m_media->add(name, *image, kPreviewSize);
            if (!m_timeline->addClip(*lane, Footage::Still, start, kStillLength, still)) {
                line(std::format("not imported: no room for {} at {} on {}", name, timecode(start),
                                 track));
                continue;
            }
            line(std::format("imported: {} at {} on {}", name, timecode(start), track));
            start = std::min(start + kStillLength, last);
        }
        m_views.timeline->refresh();
        refresh();
    }

    /// Draws the frame at the playhead, grades it, shows it and measures it.
    void refresh() {
        const double at = m_views.timeline->playhead();
        coil::Image frame{kPreviewSize.width, kPreviewSize.height};
        const std::optional<Shot> shot = m_timeline->shotAt(at);
        const Still* still = shot ? m_media->find(shot->clip.still) : nullptr;
        if (still != nullptr) {
            frame = still->frame;
        } else if (shot) {
            frame = renderFootage(shot->clip.footage, shot->offset, kPreviewSize.width,
                                  kPreviewSize.height);
        } else {
            std::ranges::fill(frame.pixels(), coil::Pixel{.r = 0, .g = 0, .b = 0, .a = 255});
        }
        const coil::Image graded = applyGrade(frame, m_grade, m_views.tone->curve());
        if (Expected<void> written = m_renderer->writeSurface(m_surface, graded); !written) {
            *m_failure = written.error();
            return;
        }
        m_views.preview->setFrame(m_surface, kPreviewSize);
        m_views.preview->setTimecode(timecode(at));
        m_views.histogram->setHistogram(histogramOf(graded));
    }

    [[nodiscard]] const Grade& grade() const noexcept { return m_grade; }

private:
    void line(std::string_view text) { *m_log << text << '\n'; }

    Timeline* m_timeline;
    MediaBin* m_media;
    const ImageLoader* m_loadImage;
    Views m_views;
    coil::render::RenderBackend* m_renderer;
    coil::render::SurfaceId m_surface;
    coil::platform::FrameScheduler* m_scheduler;
    const coil::platform::Clock* m_clock;
    std::ostream* m_log;
    std::optional<coil::Error>* m_failure;
    Grade m_grade;
    bool m_playing = false;
    coil::platform::Clock::TimePoint m_last;
    std::optional<coil::platform::ContinuousFrames> m_continuous;
};

/// The loop body: quits on a close request, hands window events and input to the window, advances
/// playback, renders when a frame is due and waits as long as the scheduler allows. Ends with
/// `failure` once set.
class Loop final : public coil::platform::AppDelegate {
public:
    Loop(coil::platform::InputSource& input, coil::platform::FrameScheduler& scheduler,
         coil::core::UiWindow& ui, Editor& editor, const std::optional<coil::Error>& failure)
        : m_input{&input}
        , m_scheduler{&scheduler}
        , m_ui{&ui}
        , m_editor{&editor}
        , m_failure{&failure} {}

    [[nodiscard]] Expected<coil::platform::IterationResult>
    iterate(std::span<const coil::platform::WindowEvent> events) override {
        for (const coil::platform::WindowEvent& event : events) {
            if (const auto* close = std::get_if<coil::platform::CloseRequested>(&event);
                close != nullptr && close->window == m_ui->window()) {
                return coil::platform::IterationResult{.wait = std::nullopt, .quit = true};
            }
            m_ui->handleWindowEvent(event);
        }
        for (const coil::platform::RawInputEvent& raw : m_input->pollInput()) {
            m_ui->handleInput(raw);
        }
        m_editor->tick();
        if (m_failure->has_value()) {
            return std::unexpected{**m_failure};
        }
        if (m_scheduler->frameDue()) {
            if (Expected<void> rendered = m_ui->renderFrame(); !rendered) {
                return std::unexpected{rendered.error()};
            }
        }
        return coil::platform::IterationResult{.wait = m_scheduler->waitBudget(), .quit = false};
    }

private:
    coil::platform::InputSource* m_input;
    coil::platform::FrameScheduler* m_scheduler;
    coil::core::UiWindow* m_ui;
    Editor* m_editor;
    const std::optional<coil::Error>* m_failure;
};

/// The widget tree and the views in it.
struct Tree {
    std::unique_ptr<coil::core::Widget> root;
    Views views;
    coil::widgets::Button* reset = nullptr;
    IconButton* toStart = nullptr;
    IconButton* toEnd = nullptr;
};

Expected<std::unique_ptr<coil::core::Widget>> previewPanel(coil::core::UiContext& context,
                                                           const TextCache& text, Tree& tree) {
    auto panel = std::make_unique<Column>(context, text, "Program", 10.0F, 8.0F);
    tree.views.preview = &panel->add(std::make_unique<PreviewView>(context, text), 0.0F);
    auto transport = std::make_unique<CentredRow>(context, 12.0F);
    tree.toStart = &transport->addChild(std::make_unique<IconButton>(context, Icon::ToStart));
    tree.views.play = &transport->addChild(std::make_unique<IconButton>(context, Icon::Play));
    tree.toEnd = &transport->addChild(std::make_unique<IconButton>(context, Icon::ToEnd));
    panel->add(std::move(transport), IconButton::kSize + 4.0F);
    return std::unique_ptr<coil::core::Widget>{std::move(panel)};
}

/// The tone curve, to lie over the histogram: across are the levels that come in, as in the
/// histogram, and upwards the ones that go out.
std::unique_ptr<coil::widgets::CurveEditor> toneCurve(coil::core::UiContext& context,
                                                      const coil::render::TextShaper& shaper,
                                                      coil::render::FontId font) {
    auto tone = std::make_unique<coil::widgets::CurveEditor>(
        context, shaper, neutralTone(),
        coil::widgets::CurveEditorStyle{
            .text = {.font = font, .size = kFontSize, .color = theme::kText},
            .background = coil::render::Color{.a = 0.0F},
            .padding = HistogramView::kInset,
            .showsGrid = false});
    constexpr coil::widgets::NumberRange kLevels{.min = 0.0, .max = 1.0};
    tone->setRanges(kLevels, kLevels);
    tone->setView({.left = 0.0, .right = 1.0, .bottom = 0.0, .top = 1.0});
    tone->setViewLocked(true);
    return tone;
}

Expected<std::unique_ptr<coil::core::Widget>> colorPanel(coil::core::UiContext& context,
                                                         const TextCache& text,
                                                         const coil::render::TextShaper& shaper,
                                                         coil::render::FontId font, Tree& tree) {
    auto panel = std::make_unique<Column>(context, text, "Color", 12.0F, 10.0F);
    tree.views.histogram = &panel->add(std::make_unique<HistogramView>(context), 0.0F);
    tree.views.tone = &tree.views.histogram->addChild(toneCurve(context, shaper, font));
    tree.views.mode =
        &panel->add(std::make_unique<ModeSwitch>(
                        context, text,
                        std::vector<std::string>{std::string{nameOf(HistogramMode::Compound)},
                                                 std::string{nameOf(HistogramMode::Rgb)}}),
                    ModeSwitch::kHeight);
    for (std::size_t index = 0; index < tree.views.sliders.size(); ++index) {
        const auto channel = static_cast<GradeChannel>(index);
        tree.views.sliders.at(index) = &panel->add(
            std::make_unique<GradeSlider>(context, text, channel), GradeSlider::kHeight);
    }
    Expected<std::unique_ptr<coil::widgets::Button>> reset = coil::widgets::Button::create(
        context, shaper,
        coil::widgets::ButtonStyle{.text = {.font = font, .size = kFontSize, .color = theme::kText},
                                   .normal = theme::kPanelRaised,
                                   .hovered = theme::kHover,
                                   .pressed = theme::kPressed},
        "Reset grade");
    if (!reset) {
        return std::unexpected{reset.error()};
    }
    tree.reset = &panel->add(std::move(*reset), 32.0F);
    return std::unique_ptr<coil::core::Widget>{std::move(panel)};
}

/// The window's widgets: preview and colour panel side by side above the timeline.
Expected<Tree> buildTree(coil::core::UiContext& context, const TextCache& text,
                         const coil::render::TextShaper& shaper, coil::render::FontId font,
                         Timeline& timeline, const MediaBin& media) {
    Tree tree{.root = std::make_unique<Background>(context), .views = {}};
    Expected<std::unique_ptr<coil::core::Widget>> preview = previewPanel(context, text, tree);
    if (!preview) {
        return std::unexpected{preview.error()};
    }
    Expected<std::unique_ptr<coil::core::Widget>> color =
        colorPanel(context, text, shaper, font, tree);
    if (!color) {
        return std::unexpected{color.error()};
    }
    auto timelineView =
        std::make_unique<ClipTimeline>(context, shaper, font, kFontSize, timeline, media);
    tree.views.timeline = timelineView.get();
    std::unique_ptr<coil::widgets::Splitter> top = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Horizontal, std::move(*preview), std::move(*color));
    top->setFraction(kPreviewFraction);
    top->setMinimums({.first = 320.0F, .second = 260.0F});
    std::unique_ptr<coil::widgets::Splitter> split = coil::widgets::Splitter::create(
        context, coil::widgets::SplitAxis::Vertical, std::move(top), std::move(timelineView));
    split->setFraction(kTopFraction);
    split->setMinimums({.first = 300.0F, .second = 120.0F});
    tree.root->addChild(std::move(split));
    return tree;
}

/// Draws with a renderer it borrows and shows captures.
class BorrowedRendering final : public WindowRendering {
public:
    explicit BorrowedRendering(coil::render::RenderBackend& renderer)
        : m_renderer{&renderer} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return std::nullopt;
    }

private:
    coil::render::RenderBackend* m_renderer;
};

/// Runs the editor in `window`, drawing with `rendering`, until the user closes it. Returns the
/// error that ended it, if any.
Expected<void> runInWindow(coil::platform::WindowSystem& windows,
                           coil::platform::InputSource& input, WindowRendering& rendering,
                           coil::platform::WindowId window, const coil::render::TextShaper& shaper,
                           coil::render::FontId font, const coil::platform::Clock& clock,
                           std::ostream& log, const ImageLoader& loadImage,
                           coil::automation::AutomationService* automation) {
    coil::core::UiContext context;
    coil::platform::FrameScheduler scheduler{clock, kFrameInterval};
    context.setFrameScheduler(&scheduler);
    const TextCache text{shaper, font, kFontSize};
    Timeline timeline = demoTimeline();
    MediaBin media;

    Expected<Tree> tree = buildTree(context, text, shaper, font, timeline, media);
    if (!tree) {
        return std::unexpected{tree.error()};
    }
    coil::render::RenderBackend& renderer = rendering.renderer();
    const Expected<coil::render::SurfaceId> surface = renderer.createSurface(kPreviewSize);
    if (!surface) {
        return std::unexpected{surface.error()};
    }
    std::optional<coil::Error> failure;
    Editor editor{timeline, media,     loadImage, tree->views, renderer,
                  *surface, scheduler, clock,     log,         failure};
    editor.connect();
    tree->reset->setOnClick([&editor] { editor.resetGrade(); });
    tree->views.play->setOnClick([&editor] { editor.togglePlay(); });
    tree->toStart->setOnClick([&editor] { editor.jumpTo(0.0); });
    tree->toEnd->setOnClick([&editor, &timeline] { editor.jumpTo(timeline.duration()); });
    editor.show(0.0);

    Expected<std::unique_ptr<coil::core::UiWindow>> ui = coil::core::UiWindow::create(
        context, windows, renderer, window, std::move(tree->root), rendering.presentation());
    Expected<void> ran = ui ? Expected<void>{} : std::unexpected{ui.error()};
    if (ui) {
        {
            const coil::automation::ScopedWindow seen{automation, **ui, "main"};
            Loop loop{input, scheduler, **ui, editor, failure};
            coil::platform::OwnLoopRunner runner{windows};
            ran = runner.run(loop);
        }
        ui->reset();
    }
    const Expected<void> destroyed = renderer.destroySurface(*surface);
    if (!ran) {
        return ran;
    }
    return destroyed;
}

} // namespace

int runVideoEditor(coil::platform::WindowSystem& windows, coil::platform::InputSource& input,
                   const RenderingFactory& rendering, const coil::render::TextShaper& shaper,
                   coil::render::FontId font, const coil::platform::Clock& clock, std::ostream& log,
                   const ImageLoader& loadImage, coil::automation::AutomationService* automation) {
    const Expected<coil::platform::WindowId> window =
        windows.createWindow({.title = std::string{kTitle}, .size = kSize, .resizable = true});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    Expected<std::unique_ptr<WindowRendering>> made = rendering(*window);
    Expected<void> ran = made ? Expected<void>{} : std::unexpected{made.error()};
    if (made) {
        ran = runInWindow(windows, input, **made, *window, shaper, font, clock, log, loadImage,
                          automation);
        made->reset(); // The renderer (and a GL context) go before the window.
    }
    const Expected<void> destroyed = windows.destroyWindow(*window);
    if (!ran) {
        reportError(ran.error());
        return 1;
    }
    if (!destroyed) {
        reportError(destroyed.error());
        return 1;
    }
    return 0;
}

int runVideoEditor(coil::platform::WindowSystem& windows, coil::platform::InputSource& input,
                   coil::render::RenderBackend& renderer, const coil::render::TextShaper& shaper,
                   coil::render::FontId font, const coil::platform::Clock& clock, std::ostream& log,
                   const ImageLoader& loadImage) {
    const RenderingFactory borrowed =
        [&renderer](
            coil::platform::WindowId /*window*/) -> Expected<std::unique_ptr<WindowRendering>> {
        return std::make_unique<BorrowedRendering>(renderer);
    };
    return runVideoEditor(windows, input, borrowed, shaper, font, clock, log, loadImage);
}

} // namespace video_editor
