#include <coil/foundation/value.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

namespace {

using coil::foundation::Value;

TEST(Value, HoldsExactlyWhatItWasGiven) {
    EXPECT_TRUE(Value{}.isNull());
    EXPECT_FALSE(Value{false}.isNull());
    EXPECT_TRUE(Value{true}.valueOr(false));
    EXPECT_EQ(Value{7}.valueOr(std::int64_t{0}), 7);
    EXPECT_DOUBLE_EQ(Value{0.5}.valueOr(0.0), 0.5);
    EXPECT_EQ(Value{"text"}.valueOr(std::string{}), "text") << "a literal is not a boolean";
    EXPECT_EQ(Value{7}.as<double>(), nullptr) << "nothing is converted";
    EXPECT_DOUBLE_EQ(Value{7}.valueOr(1.5), 1.5);
}

TEST(Value, FindsValuesByName) {
    const Value size{Value::Map{{"side", Value{2048}}, {"tags", Value{Value::Array{Value{"a"}}}}}};
    EXPECT_EQ(size.at("side"), Value{2048});
    EXPECT_EQ(size.at("tags"), Value{Value::Array{Value{"a"}}});
    EXPECT_TRUE(size.at("height").isNull());
    EXPECT_TRUE(Value{"text"}.at("side").isNull()) << "not a map";
}

TEST(Value, IsEqualByTypeAndContents) {
    const Value nested{Value::Map{{"list", Value{Value::Array{Value{1}, Value{}}}}}};
    EXPECT_EQ(nested, (Value{Value::Map{{"list", Value{Value::Array{Value{1}, Value{}}}}}}));
    EXPECT_NE(nested, Value{Value::Map{}});
    EXPECT_NE(Value{1}, Value{1.0});
    EXPECT_NE(Value{}, Value{false});
}

} // namespace
