#include <coil/core/automation.hpp>

#include <string_view>

namespace coil::core {

// Red stub (SPEC-0039).
std::string_view toString(AutomationRole /*role*/) noexcept {
    return {};
}

} // namespace coil::core
