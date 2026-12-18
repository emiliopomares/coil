#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>

#include <string>
#include <string_view>

namespace coil::json {

/// The value that JSON text `text` writes down (RFC 8259): objects become Maps, arrays Arrays,
/// whole numbers that fit std::int64_t whole numbers, other numbers doubles. Fails with
/// InvalidArgument, saying where, for text that is not JSON, and for nesting deeper than 256 levels
/// (the text may come from anyone).
[[nodiscard]] Expected<foundation::Value> parse(std::string_view text);

/// `value` written as compact JSON, names in order. A double always has a fraction or an exponent,
/// so it reads back as a double. Doubles that are not finite are written as null, the only thing
/// JSON has for them; bytes that are not UTF-8 as U+FFFD.
[[nodiscard]] std::string serialize(const foundation::Value& value);

} // namespace coil::json
