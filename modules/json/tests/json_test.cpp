// coil::json: values to JSON text and back.
#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>
#include <coil/json/json.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Value;

TEST(Json, ReadsEveryKindOfValue) {
    const auto parsed = coil::json::parse(
        R"({"a": [1, 2.5, "x", true, null], "b": {"c": -7}, "big": 18446744073709551615})");
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message();
    const auto* items = parsed->at("a").as<Value::Array>();
    ASSERT_NE(items, nullptr);
    EXPECT_EQ(*items,
              (Value::Array{Value{std::int64_t{1}}, Value{2.5}, Value{"x"}, Value{true}, Value{}}));
    EXPECT_EQ(parsed->at("b").at("c"), Value{std::int64_t{-7}});
    EXPECT_EQ(parsed->at("big").as<double>() != nullptr, true) << "too big for a whole number";
}

TEST(Json, WritesWhatItReads) {
    const Value value{Value::Map{{"name", Value{"Oak \"tree\""}},
                                 {"count", Value{std::int64_t{3}}},
                                 {"ratio", Value{0.5}},
                                 {"list", Value{Value::Array{Value{false}, Value{}}}}}};
    const std::string text = coil::json::serialize(value);
    EXPECT_EQ(text, R"({"count":3,"list":[false,null],"name":"Oak \"tree\"","ratio":0.5})");
    EXPECT_EQ(coil::json::parse(text).value_or(Value{}), value);
}

TEST(Json, TextThatIsNotJsonFails) {
    EXPECT_EQ(coil::json::parse("{\"a\": ").error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(coil::json::parse("").error().code(), ErrorCode::InvalidArgument);
}

TEST(Json, NumbersJsonCannotHoldBecomeNull) {
    EXPECT_EQ(coil::json::serialize(Value{std::numeric_limits<double>::infinity()}), "null");
    EXPECT_EQ(coil::json::serialize(Value{std::string{"\xFF"}}), "\"\xEF\xBF\xBD\"")
        << "a byte that is not UTF-8 is replaced";
}

TEST(Json, ReadsEscapesAndCharactersBeyondTheBasicPlane) {
    EXPECT_EQ(coil::json::parse(R"("a\"b\\c\/\n\t\u00e9\ud83d\ude00")").value_or(Value{}),
              Value{"a\"b\\c/\n\t\xC3\xA9\xF0\x9F\x98\x80"});
    EXPECT_FALSE(coil::json::parse(R"("\ud83d")").has_value()) << "half a surrogate pair";
    EXPECT_FALSE(coil::json::parse("\"a\nb\"").has_value()) << "a raw line break";
    EXPECT_EQ(coil::json::serialize(Value{"a\"\x01"}), R"("a\"\u0001")");
}

TEST(Json, NumbersKeepTheirKind) {
    EXPECT_EQ(coil::json::parse("2").value_or(Value{}), Value{std::int64_t{2}});
    EXPECT_EQ(coil::json::parse("2.0").value_or(Value{}), Value{2.0});
    EXPECT_EQ(coil::json::parse("-1e3").value_or(Value{}), Value{-1000.0});
    EXPECT_EQ(coil::json::serialize(Value{2.0}), "2.0");
    EXPECT_FALSE(coil::json::parse("01").has_value());
    EXPECT_FALSE(coil::json::parse("1.").has_value());
    EXPECT_FALSE(coil::json::parse("1 2").has_value()) << "something after the value";
}

TEST(Json, RefusesNestingThatIsTooDeep) {
    const std::string deep(300, '[');
    EXPECT_EQ(coil::json::parse(deep).error().code(), ErrorCode::InvalidArgument);
    const std::string fine = std::string(100, '[') + std::string(100, ']');
    EXPECT_TRUE(coil::json::parse(fine).has_value());
}

} // namespace
