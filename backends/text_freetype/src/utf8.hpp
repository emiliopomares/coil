#pragma once

#include <string_view>

namespace coil::text_freetype::detail {

/// Whether `text` is valid UTF-8: no stray or missing continuation bytes, no overlong forms, no
/// surrogates, nothing above U+10FFFF (SPEC-0031 §4.3). HarfBuzz would substitute instead.
[[nodiscard]] bool isValidUtf8(std::string_view text);

} // namespace coil::text_freetype::detail
