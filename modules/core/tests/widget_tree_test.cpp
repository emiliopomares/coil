// SPEC-0036: widget tree ownership and mutation.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <iterator>
#include <memory>
#include <ostream>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using coil::core::UiContext;
using coil::core::Widget;
using coil::core::WidgetHandle;

/// What a Probe saw in its destructor (AC-5).
struct Destruction {
    std::string_view name;
    bool parentWasNull = false;
    bool ancestorsWereStale = false;

    friend bool operator==(const Destruction&, const Destruction&) = default;

    friend std::ostream& operator<<(std::ostream& out, const Destruction& record) {
        return out << "{" << record.name << ", parentWasNull " << record.parentWasNull
                   << ", ancestorsWereStale " << record.ancestorsWereStale << "}";
    }
};

/// Destructions in order. Fixed capacity, so recording one in a destructor can't throw.
struct DestructionLog {
    std::array<Destruction, 8> entries{};
    std::size_t size = 0;

    [[nodiscard]] std::vector<Destruction> recorded() const {
        return {entries.begin(), std::next(entries.begin(), static_cast<std::ptrdiff_t>(size))};
    }
};

/// A custom widget defined outside `core`, using only its public headers. If given a log, it
/// records its destruction there, with whether its parent was null and whether every handle in
/// `ancestors` was stale.
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui, std::string_view name = {}, DestructionLog* log = nullptr,
                   std::vector<WidgetHandle> ancestors = {})
        : Widget(ui)
        , m_name{name}
        , m_log{log}
        , m_ancestors{std::move(ancestors)} {}

    ~Probe() override {
        if (m_log == nullptr || m_log->size == m_log->entries.size()) {
            return;
        }
        bool stale = true;
        for (const WidgetHandle ancestor : m_ancestors) {
            stale = stale && context().resolve(ancestor) == nullptr;
        }
        // In range: checked above.
        *std::next(m_log->entries.begin(), static_cast<std::ptrdiff_t>(m_log->size)) = Destruction{
            .name = m_name, .parentWasNull = parent() == nullptr, .ancestorsWereStale = stale};
        ++m_log->size;
    }

    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;
    Probe(Probe&&) = delete;
    Probe& operator=(Probe&&) = delete;

private:
    std::string_view m_name;
    DestructionLog* m_log;
    std::vector<WidgetHandle> m_ancestors;
};

/// `parent`'s children, in order.
std::vector<Widget*> childrenOf(const Widget& parent) {
    std::vector<Widget*> children;
    children.reserve(parent.childCount());
    for (std::size_t i = 0; i < parent.childCount(); ++i) {
        children.push_back(&parent.childAt(i));
    }
    return children;
}

TEST(WidgetTree, AC1_AddChildTakesOwnership) {
    UiContext ui;
    Probe parent{ui};
    auto owned = std::make_unique<Probe>(ui);
    Probe* const raw = owned.get();
    const WidgetHandle handle = raw->handle();
    const Probe& child = parent.addChild(std::move(owned));
    EXPECT_EQ(&child, raw);
    EXPECT_EQ(child.parent(), &parent);
    EXPECT_EQ(parent.childCount(), 1U);
    EXPECT_EQ(childrenOf(parent), std::vector<Widget*>{raw});
    EXPECT_EQ(child.handle(), handle);
    EXPECT_EQ(ui.resolve(handle), raw);
}

TEST(WidgetTree, AC2_InsertChildKeepsOrder) {
    UiContext ui;
    Probe parent{ui};
    Widget& a = parent.addChild(std::make_unique<Probe>(ui));
    Widget& c = parent.addChild(std::make_unique<Probe>(ui));
    Widget& b = parent.insertChild(1, std::make_unique<Probe>(ui));
    Widget& d = parent.insertChild(3, std::make_unique<Probe>(ui));
    Widget& e = parent.insertChild(0, std::make_unique<Probe>(ui));
    EXPECT_EQ(childrenOf(parent), (std::vector<Widget*>{&e, &a, &b, &c, &d}));
}

TEST(WidgetTree, AC3_RemoveChildDestroysSubtree) {
    UiContext ui;
    Probe parent{ui};
    Widget& a = parent.addChild(std::make_unique<Probe>(ui));
    Widget& b = parent.addChild(std::make_unique<Probe>(ui));
    Widget& c = parent.addChild(std::make_unique<Probe>(ui));
    Widget& b1 = b.addChild(std::make_unique<Probe>(ui));
    Widget& b2 = b1.addChild(std::make_unique<Probe>(ui));
    const WidgetHandle hb = b.handle();
    const WidgetHandle hb1 = b1.handle();
    const WidgetHandle hb2 = b2.handle();
    const std::size_t before = ui.widgetCount();

    parent.removeChild(b);

    EXPECT_EQ(ui.resolve(hb), nullptr);
    EXPECT_EQ(ui.resolve(hb1), nullptr);
    EXPECT_EQ(ui.resolve(hb2), nullptr);
    EXPECT_EQ(ui.widgetCount(), before - 3);
    EXPECT_EQ(childrenOf(parent), (std::vector<Widget*>{&a, &c}));
    EXPECT_EQ(ui.resolve(a.handle()), &a);
    EXPECT_EQ(ui.resolve(c.handle()), &c);
}

TEST(WidgetTree, AC4_TakeChildMovesSubtree) {
    UiContext ui;
    Probe p{ui};
    Probe q{ui};
    Widget& a = p.addChild(std::make_unique<Probe>(ui));
    Widget& b = p.addChild(std::make_unique<Probe>(ui));
    Widget& b1 = b.addChild(std::make_unique<Probe>(ui));
    const std::size_t count = ui.widgetCount();

    std::unique_ptr<Widget> taken = p.takeChild(b);
    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(taken.get(), &b);
    EXPECT_EQ(b.parent(), nullptr);
    EXPECT_EQ(ui.resolve(b.handle()), &b);
    EXPECT_EQ(ui.resolve(b1.handle()), &b1);
    EXPECT_EQ(ui.widgetCount(), count);

    Widget& moved = q.addChild(std::move(taken));
    EXPECT_EQ(&moved, &b);
    EXPECT_EQ(b.parent(), &q);
    EXPECT_EQ(b1.parent(), &b);
    EXPECT_EQ(childrenOf(p), std::vector<Widget*>{&a});
    EXPECT_EQ(childrenOf(q), std::vector<Widget*>{&b});
    EXPECT_EQ(childrenOf(b), std::vector<Widget*>{&b1});
    EXPECT_EQ(ui.widgetCount(), count);
}

TEST(WidgetTree, AC5_DestructionOrder) {
    DestructionLog log;
    UiContext ui;
    auto p = std::make_unique<Probe>(ui, "P", &log);
    const WidgetHandle hp = p->handle();
    static_cast<void>(p->addChild(std::make_unique<Probe>(ui, "A", &log, std::vector{hp})));
    Widget& b = p->addChild(std::make_unique<Probe>(ui, "B", &log, std::vector{hp}));
    static_cast<void>(
        b.addChild(std::make_unique<Probe>(ui, "B1", &log, std::vector{b.handle(), hp})));

    p.reset();

    const std::vector<Destruction> expected{
        {.name = "P", .parentWasNull = true, .ancestorsWereStale = true},
        {.name = "B", .parentWasNull = true, .ancestorsWereStale = true},
        {.name = "B1", .parentWasNull = true, .ancestorsWereStale = true},
        {.name = "A", .parentWasNull = true, .ancestorsWereStale = true},
    };
    EXPECT_EQ(log.recorded(), expected);
    EXPECT_EQ(ui.widgetCount(), 0U);
}

// In every death statement the contexts are declared before the widgets, so the widgets are
// destroyed first and only the intended precondition can fail.
TEST(WidgetTreeDeathTest, AC6_InvalidMutationsDie) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe parent{ui};
            static_cast<void>(parent.addChild(std::unique_ptr<Probe>{}));
        },
        "precondition failed")
        << "null child";
    EXPECT_DEATH(
        {
            UiContext mine;
            UiContext other;
            Probe parent{mine};
            static_cast<void>(parent.addChild(std::make_unique<Probe>(other)));
        },
        "precondition failed")
        << "child from another context";
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe parent{ui};
            static_cast<void>(parent.insertChild(1, std::make_unique<Probe>(ui)));
        },
        "precondition failed")
        << "insert index past the end";
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe parent{ui};
            Probe stranger{ui};
            parent.removeChild(stranger);
        },
        "precondition failed")
        << "removeChild of a non-child";
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe parent{ui};
            Probe stranger{ui};
            static_cast<void>(parent.takeChild(stranger));
        },
        "precondition failed")
        << "takeChild of a non-child";
    EXPECT_DEATH(
        {
            UiContext ui;
            const Probe parent{ui};
            static_cast<void>(parent.childAt(0));
        },
        "precondition failed")
        << "childAt past the end";
}

TEST(WidgetTreeDeathTest, AC7_OffThreadMutationDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe parent{ui};
            auto child = std::make_unique<Probe>(ui);
            std::thread other{[&] { static_cast<void>(parent.addChild(std::move(child))); }};
            other.join();
        },
        "precondition failed");
}

} // namespace
