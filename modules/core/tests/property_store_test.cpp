#include <coil/core/property_store.hpp>
#include <coil/foundation/value.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace {

using coil::core::PropertyStore;
using coil::foundation::Value;

/// Binds `path`, adding each value shown to `shown`.
[[nodiscard]] PropertyStore::Binding note(PropertyStore& store, std::vector<Value>& shown) {
    return store.bind("zoom", [&shown](const Value& value) { shown.push_back(value); });
}

TEST(PropertyStore, ABindingShowsTheValueNowAndAfterEachChange) {
    PropertyStore store;
    EXPECT_TRUE(store.get("zoom").isNull());
    std::vector<Value> shown;
    const PropertyStore::Binding binding = note(store, shown);
    store.set("zoom", Value{2.0});
    store.set("zoom", Value{2.0});
    store.set("other", Value{3.0});
    store.set("zoom", {});
    EXPECT_EQ(shown, (std::vector{Value{}, Value{2.0}, Value{}}));
    EXPECT_EQ(store.get("other"), Value{3.0});
}

TEST(PropertyStore, ABindingEndsWithItsResult) {
    PropertyStore store;
    std::vector<Value> shown;
    PropertyStore::Binding kept;
    {
        PropertyStore::Binding binding = note(store, shown);
        kept = std::move(binding);
    }
    store.set("zoom", Value{1});
    EXPECT_EQ(shown.size(), 2U) << "moving it keeps it";
    kept = {};
    store.set("zoom", Value{2});
    EXPECT_EQ(shown.size(), 2U);
}

TEST(PropertyStore, ABindingMayOutliveTheStore) {
    std::vector<Value> shown;
    PropertyStore::Binding binding;
    {
        PropertyStore store;
        binding = note(store, shown);
    }
    binding = {};
    EXPECT_EQ(shown, std::vector{Value{}});
}

TEST(PropertyStore, BindingsMaySetValuesAndEndBindings) {
    PropertyStore store;
    std::optional<PropertyStore::Binding> once;
    int onceCalls = 0;
    once = store.bind("zoom", [&once, &onceCalls](const Value& value) {
        if (!value.isNull()) {
            ++onceCalls;
            once.reset(); // Ends itself while it runs.
        }
    });
    const PropertyStore::Binding limit = store.bind("zoom", [&store](const Value& value) {
        if (value.valueOr(0.0) > 4.0) {
            store.set("zoom", Value{4.0});
        }
    });
    std::vector<Value> shown;
    const PropertyStore::Binding last = note(store, shown);
    store.set("zoom", Value{9.0});
    EXPECT_EQ(store.get("zoom"), Value{4.0});
    EXPECT_EQ(shown.back(), Value{4.0});
    EXPECT_FALSE(std::ranges::contains(shown, Value{9.0})) << "a value that is gone was shown";
    EXPECT_EQ(onceCalls, 1);
}

} // namespace
