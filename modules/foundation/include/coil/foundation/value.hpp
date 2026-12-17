#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::foundation {

/// A piece of data whose type is known only when the program runs: the arguments and results of
/// commands, and the values of properties (ADR-0008). Null, a boolean, a whole number, a number, a
/// text, a list of values, or values by name. Copying copies everything.
class Value {
public:
    using Array = std::vector<Value>;
    using Map = std::map<std::string, Value, std::less<>>;

    /// Null: no value.
    Value() noexcept = default;

    explicit Value(std::same_as<bool> auto value) noexcept
        : m_data{value} {}

    explicit Value(std::signed_integral auto value) noexcept
        : m_data{std::int64_t{value}} {}

    explicit Value(double value) noexcept
        : m_data{value} {}

    explicit Value(std::string value) noexcept
        : m_data{std::move(value)} {}

    explicit Value(const char* value)
        : m_data{std::string{value}} {}

    explicit Value(Array value) noexcept
        : m_data{std::move(value)} {}

    explicit Value(Map value) noexcept
        : m_data{std::move(value)} {}

    [[nodiscard]] bool isNull() const noexcept {
        return std::holds_alternative<std::monostate>(m_data);
    }

    /// What it holds if that is exactly a T (bool, std::int64_t, double, std::string, Array or
    /// Map), else nullptr.
    template <typename T>
    [[nodiscard]] const T* as() const noexcept {
        return std::get_if<T>(&m_data);
    }

    /// What it holds if that is exactly a T, else `fallback`.
    template <typename T>
    [[nodiscard]] T valueOr(const T& fallback) const {
        const T* const held = as<T>();
        return held != nullptr ? *held : fallback;
    }

    /// The value called `name` in a Map; null if there is none or this is not a Map. Valid as long
    /// as this value is.
    [[nodiscard]] const Value& at(std::string_view name) const noexcept;

    /// Equal types and contents: the whole number 1 is not the number 1.0.
    friend bool operator==(const Value& a, const Value& b);

private:
    std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Map> m_data;
};

} // namespace coil::foundation
