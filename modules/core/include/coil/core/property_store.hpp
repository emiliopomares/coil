#pragma once

#include <coil/foundation/value.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace coil::core {

/// The state that an application shows, as values by path ("commands.scene.save.running"), each
/// with those who want to know when it changes (ADR-0008). UI thread only.
class PropertyStore {
    struct Bindings;

public:
    using Show = std::function<void(const foundation::Value&)>;

    /// Keeps one bind() going; it ends when this goes. May outlive the store.
    class Binding {
    public:
        /// Keeps nothing.
        Binding() noexcept = default;
        Binding(Binding&& other) noexcept;
        Binding& operator=(Binding&& other) noexcept;
        Binding(const Binding&) = delete;
        Binding& operator=(const Binding&) = delete;
        ~Binding();

    private:
        friend class PropertyStore;
        Binding(const std::shared_ptr<Bindings>& bindings, std::uint64_t id);

        void release() noexcept;

        std::weak_ptr<Bindings> m_bindings;
        std::uint64_t m_id = 0;
    };

    PropertyStore();
    PropertyStore(const PropertyStore&) = delete;
    PropertyStore& operator=(const PropertyStore&) = delete;
    PropertyStore(PropertyStore&&) = delete;
    PropertyStore& operator=(PropertyStore&&) = delete;
    ~PropertyStore();

    /// The value at `path`; null if none was set.
    [[nodiscard]] foundation::Value get(std::string_view path) const;

    /// Sets the value at `path` (null: none) and, if that changes it, shows it to its bindings, in
    /// the order they were made, before returning.
    void set(std::string_view path, const foundation::Value& value);

    /// Calls `show` with the value at `path` now, and again after each change until the result is
    /// destroyed. `show` may use the store: if it sets this very value, the bindings end with the
    /// newest one.
    [[nodiscard]] Binding bind(std::string path, Show show);

private:
    std::map<std::string, foundation::Value, std::less<>> m_values;
    std::shared_ptr<Bindings> m_bindings;
};

} // namespace coil::core
