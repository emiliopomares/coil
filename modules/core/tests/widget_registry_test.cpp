// SPEC-0035: UiContext, the Widget base and generational WidgetHandles.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <thread>

namespace {

using coil::core::UiContext;
using coil::core::Widget;
using coil::core::WidgetHandle;

/// A custom widget defined outside `core`, using only its public headers (rule 8).
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui)
        : Widget(ui) {}
};

TEST(WidgetRegistry, AC1_NullHandleResolvesToNothing) {
    const UiContext ui;
    const WidgetHandle handle;
    EXPECT_TRUE(handle.isNull());
    EXPECT_EQ(ui.resolve(handle), nullptr);
    EXPECT_EQ(ui.widgetCount(), 0U);
}

TEST(WidgetRegistry, AC2_ConstructionRegisters) {
    UiContext ui;
    const Probe probe{ui};
    EXPECT_FALSE(probe.handle().isNull());
    EXPECT_EQ(ui.resolve(probe.handle()), &probe);
    EXPECT_EQ(&probe.context(), &ui);
    EXPECT_EQ(ui.widgetCount(), 1U);
}

TEST(WidgetRegistry, AC3_HandlesAreDistinctAndCopyable) {
    UiContext ui;
    const Probe first{ui};
    const Probe second{ui};
    EXPECT_NE(first.handle(), second.handle());
    EXPECT_EQ(ui.resolve(first.handle()), &first);
    EXPECT_EQ(ui.resolve(second.handle()), &second);
    const WidgetHandle copy = first.handle();
    EXPECT_EQ(copy, first.handle());
    EXPECT_EQ(ui.resolve(copy), &first);
}

TEST(WidgetRegistry, AC4_DestructionUnregisters) {
    UiContext ui;
    auto doomed = std::make_unique<Probe>(ui);
    const Probe survivor{ui};
    const WidgetHandle doomedHandle = doomed->handle();
    // Control: registered before it is destroyed, so an empty registry can't pass.
    ASSERT_EQ(ui.resolve(doomedHandle), doomed.get());
    doomed.reset();
    EXPECT_EQ(ui.resolve(doomedHandle), nullptr);
    EXPECT_EQ(ui.widgetCount(), 1U);
    EXPECT_EQ(ui.resolve(survivor.handle()), &survivor);
}

TEST(WidgetRegistry, AC5_ReusedSlotsDontResolveStaleHandles) {
    UiContext ui;
    WidgetHandle stale;
    {
        const Probe probe{ui};
        stale = probe.handle();
    }
    // Control: a real handle, so a null one can't pass.
    ASSERT_FALSE(stale.isNull());
    for (int i = 0; i < 100; ++i) {
        const Probe probe{ui};
        EXPECT_EQ(ui.resolve(stale), nullptr) << "after creation " << i;
        EXPECT_NE(probe.handle(), stale) << "creation " << i;
        EXPECT_EQ(ui.resolve(probe.handle()), &probe) << "creation " << i;
    }
}

TEST(WidgetRegistryDeathTest, AC6_OffThreadUseDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            std::thread other{[&ui] { const Probe probe{ui}; }};
            other.join();
        },
        "precondition failed");
}

TEST(WidgetRegistryDeathTest, AC7_ContextOutlivedByWidgetDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            auto ui = std::make_unique<UiContext>();
            const Probe probe{*ui};
            ui.reset();
        },
        "precondition failed");
}

} // namespace
