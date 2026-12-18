#include <coil/foundation/error.hpp>
#include <coil/foundation/value.hpp>
#include <coil/json/json.hpp>

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace coil::json {

namespace {

using foundation::Value;

/// Deeper nesting is refused: the reader recurses, and its input may come from anyone.
constexpr int kMaxDepth = 256;

/// Appends code point `code` to `out` as UTF-8.
void appendUtf8(std::string& out, std::uint32_t code) {
    const auto byte = [&out](std::uint32_t bits) { out += static_cast<char>(bits); };
    if (code < 0x80U) {
        byte(code);
    } else if (code < 0x800U) {
        byte(0xC0U | (code >> 6U));
        byte(0x80U | (code & 0x3FU));
    } else if (code < 0x10000U) {
        byte(0xE0U | (code >> 12U));
        byte(0x80U | ((code >> 6U) & 0x3FU));
        byte(0x80U | (code & 0x3FU));
    } else {
        byte(0xF0U | (code >> 18U));
        byte(0x80U | ((code >> 12U) & 0x3FU));
        byte(0x80U | ((code >> 6U) & 0x3FU));
        byte(0x80U | (code & 0x3FU));
    }
}

/// Reads one JSON text (RFC 8259).
class Reader {
public:
    explicit Reader(std::string_view text)
        : m_text{text} {}

    [[nodiscard]] Expected<Value> document() {
        std::optional<Value> value = read(0);
        skipSpace();
        if (!value || m_at != m_text.size()) {
            return foundation::makeUnexpected(
                ErrorCode::InvalidArgument,
                std::format("not JSON at byte {}: {}", m_at,
                            m_error.empty() ? "unexpected text" : m_error));
        }
        return std::move(*value);
    }

private:
    /// Keeps the first reason the text is not JSON.
    void note(std::string_view why) {
        if (m_error.empty()) {
            m_error = why;
        }
    }

    [[nodiscard]] std::optional<Value> fail(std::string_view why) {
        note(why);
        return std::nullopt;
    }

    void skipSpace() {
        while (m_at < m_text.size() && (m_text.at(m_at) == ' ' || m_text.at(m_at) == '\t' ||
                                        m_text.at(m_at) == '\n' || m_text.at(m_at) == '\r')) {
            ++m_at;
        }
    }

    [[nodiscard]] bool take(std::string_view word) {
        if (m_text.substr(m_at).starts_with(word)) {
            m_at += word.size();
            return true;
        }
        return false;
    }

    [[nodiscard]] std::optional<Value> read(int depth) {
        if (depth > kMaxDepth) {
            return fail("nested too deeply");
        }
        skipSpace();
        if (m_at >= m_text.size()) {
            return fail("unexpected end");
        }
        const char first = m_text.at(m_at);
        if (first == '{') {
            return object(depth);
        }
        if (first == '[') {
            return array(depth);
        }
        if (first == '"') {
            std::optional<std::string> text = string();
            return text ? std::optional{Value{std::move(*text)}} : std::nullopt;
        }
        if (take("true")) {
            return Value{true};
        }
        if (take("false")) {
            return Value{false};
        }
        if (take("null")) {
            return Value{};
        }
        return number();
    }

    [[nodiscard]] std::optional<Value> object(int depth) {
        ++m_at; // {
        Value::Map members;
        skipSpace();
        if (take("}")) {
            return Value{std::move(members)};
        }
        while (true) {
            skipSpace();
            if (m_at >= m_text.size() || m_text.at(m_at) != '"') {
                return fail("expected a name");
            }
            std::optional<std::string> name = string();
            skipSpace();
            if (!name || !take(":")) {
                return fail("expected ':'");
            }
            std::optional<Value> member = read(depth + 1);
            if (!member) {
                return std::nullopt;
            }
            members.insert_or_assign(std::move(*name), std::move(*member));
            skipSpace();
            if (take("}")) {
                return Value{std::move(members)};
            }
            if (!take(",")) {
                return fail("expected ',' or '}'");
            }
        }
    }

    [[nodiscard]] std::optional<Value> array(int depth) {
        ++m_at; // [
        Value::Array items;
        skipSpace();
        if (take("]")) {
            return Value{std::move(items)};
        }
        while (true) {
            std::optional<Value> item = read(depth + 1);
            if (!item) {
                return std::nullopt;
            }
            items.push_back(std::move(*item));
            skipSpace();
            if (take("]")) {
                return Value{std::move(items)};
            }
            if (!take(",")) {
                return fail("expected ',' or ']'");
            }
        }
    }

    [[nodiscard]] std::optional<std::uint32_t> hex4() {
        if (m_at + 4 > m_text.size()) {
            return std::nullopt;
        }
        std::uint32_t code = 0;
        const char* begin = m_text.substr(m_at, 4).data();
        const auto [end, error] = std::from_chars(begin, begin + 4, code, 16);
        if (error != std::errc{} || end != begin + 4) {
            return std::nullopt;
        }
        m_at += 4;
        return code;
    }

    /// The code point of the escape \uXXXX (and its low surrogate) after "\u".
    [[nodiscard]] std::optional<std::uint32_t> unicodeEscape() {
        std::optional<std::uint32_t> code = hex4();
        if (code && *code >= 0xD800U && *code < 0xDC00U) {
            if (!take("\\u")) {
                return std::nullopt;
            }
            const std::optional<std::uint32_t> low = hex4();
            if (!low || *low < 0xDC00U || *low >= 0xE000U) {
                return std::nullopt;
            }
            return 0x10000U + ((*code - 0xD800U) << 10U) + (*low - 0xDC00U);
        }
        if (code && *code >= 0xDC00U && *code < 0xE000U) {
            return std::nullopt; // A low surrogate alone.
        }
        return code;
    }

    [[nodiscard]] std::optional<std::string> string() {
        ++m_at; // "
        std::string out;
        while (m_at < m_text.size()) {
            const char next = m_text.at(m_at++);
            if (next == '"') {
                return out;
            }
            if (static_cast<unsigned char>(next) < 0x20U) {
                note("a control character in a string");
                return std::nullopt;
            }
            if (next != '\\') {
                out += next;
                continue;
            }
            if (m_at >= m_text.size()) {
                break;
            }
            const char escaped = m_text.at(m_at++);
            switch (escaped) {
            case '"':
            case '\\':
            case '/':
                out += escaped;
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u':
                if (const std::optional<std::uint32_t> code = unicodeEscape()) {
                    appendUtf8(out, *code);
                    break;
                }
                note("a bad \\u escape");
                return std::nullopt;
            default:
                note("a bad escape");
                return std::nullopt;
            }
        }
        note("an unfinished string");
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Value> number() {
        const std::size_t start = m_at;
        const auto digits = [this] {
            const std::size_t from = m_at;
            while (m_at < m_text.size() && m_text.at(m_at) >= '0' && m_text.at(m_at) <= '9') {
                ++m_at;
            }
            return m_at > from;
        };
        static_cast<void>(take("-"));
        const std::size_t integer = m_at;
        if (!digits() || (m_text.at(integer) == '0' && m_at - integer > 1)) {
            return fail("expected a value");
        }
        bool whole = true;
        if (take(".")) {
            whole = false;
            if (!digits()) {
                return fail("expected digits after '.'");
            }
        }
        if (take("e") || take("E")) {
            whole = false;
            if (!take("+")) {
                static_cast<void>(take("-"));
            }
            if (!digits()) {
                return fail("expected an exponent");
            }
        }
        const std::string_view spelled = m_text.substr(start, m_at - start);
        if (whole) {
            std::int64_t value = 0;
            const auto [end, error] =
                std::from_chars(spelled.data(), spelled.data() + spelled.size(), value);
            if (error == std::errc{} && end == spelled.data() + spelled.size()) {
                return Value{value};
            }
        }
        double value = 0.0;
        const auto [end, error] =
            std::from_chars(spelled.data(), spelled.data() + spelled.size(), value);
        if (end != spelled.data() + spelled.size() ||
            (error != std::errc{} && error != std::errc::result_out_of_range)) {
            return fail("a bad number");
        }
        return Value{value};
    }

    std::string_view m_text;
    std::size_t m_at = 0;
    std::string m_error;
};

/// The length of the valid UTF-8 sequence at the start of `text`, or 0 if it does not start with
/// one.
std::size_t utf8Length(std::string_view text) {
    const auto at = [&text](std::size_t index) {
        return static_cast<unsigned char>(text.at(index));
    };
    const unsigned char lead = at(0);
    std::size_t length = 0;
    std::uint32_t least = 0;
    if (lead < 0x80U) {
        return 1;
    }
    if ((lead & 0xE0U) == 0xC0U) {
        length = 2;
        least = 0x80U;
    } else if ((lead & 0xF0U) == 0xE0U) {
        length = 3;
        least = 0x800U;
    } else if ((lead & 0xF8U) == 0xF0U) {
        length = 4;
        least = 0x10000U;
    } else {
        return 0;
    }
    if (text.size() < length) {
        return 0;
    }
    std::uint32_t code = lead & (0x7FU >> length);
    for (std::size_t index = 1; index < length; ++index) {
        if ((at(index) & 0xC0U) != 0x80U) {
            return 0;
        }
        code = (code << 6U) | (at(index) & 0x3FU);
    }
    const bool surrogate = code >= 0xD800U && code < 0xE000U;
    return code >= least && code <= 0x10FFFFU && !surrogate ? length : 0;
}

void writeString(std::string& out, std::string_view text) {
    out += '"';
    while (!text.empty()) {
        const char next = text.front();
        const std::size_t length = utf8Length(text);
        if (length == 0) {
            out += "\xEF\xBF\xBD"; // Not UTF-8: U+FFFD in its place.
            text.remove_prefix(1);
            continue;
        }
        if (next == '"' || next == '\\') {
            out += '\\';
            out += next;
        } else if (static_cast<unsigned char>(next) < 0x20U) {
            out += std::format("\\u{:04x}", static_cast<unsigned>(next));
        } else {
            out += text.substr(0, length);
        }
        text.remove_prefix(length);
    }
    out += '"';
}

void write(std::string& out, const Value& value) {
    if (const auto* flag = value.as<bool>()) {
        out += *flag ? "true" : "false";
    } else if (const auto* whole = value.as<std::int64_t>()) {
        out += std::to_string(*whole);
    } else if (const auto* number = value.as<double>()) {
        if (!std::isfinite(*number)) {
            out += "null"; // JSON has nothing else for it.
            return;
        }
        std::string spelled = std::format("{}", *number);
        // Keep it a number with a fraction, so that it reads back as one, not as a whole number.
        if (spelled.find_first_of(".e") == std::string::npos) {
            spelled += ".0";
        }
        out += spelled;
    } else if (const auto* text = value.as<std::string>()) {
        writeString(out, *text);
    } else if (const auto* items = value.as<Value::Array>()) {
        out += '[';
        for (std::size_t index = 0; index < items->size(); ++index) {
            if (index > 0) {
                out += ',';
            }
            write(out, items->at(index));
        }
        out += ']';
    } else if (const auto* members = value.as<Value::Map>()) {
        out += '{';
        bool first = true;
        for (const auto& [name, member] : *members) {
            if (!std::exchange(first, false)) {
                out += ',';
            }
            writeString(out, name);
            out += ':';
            write(out, member);
        }
        out += '}';
    } else {
        out += "null";
    }
}

} // namespace

Expected<foundation::Value> parse(std::string_view text) {
    return Reader{text}.document();
}

std::string serialize(const foundation::Value& value) {
    std::string out;
    write(out, value);
    return out;
}

} // namespace coil::json
