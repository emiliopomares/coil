#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>

#include <string>
#include <string_view>

namespace coil::platform::testing {

/// A clipboard of its own for each test, which can be made to fail.
class FakeClipboard final : public Clipboard {
public:
    [[nodiscard]] Expected<std::string> text() override {
        if (m_unavailable) {
            return makeUnexpected(ErrorCode::Unavailable, "the test made the clipboard fail");
        }
        return m_text;
    }

    [[nodiscard]] Expected<void> setText(std::string_view text) override {
        if (m_unavailable) {
            return makeUnexpected(ErrorCode::Unavailable, "the test made the clipboard fail");
        }
        m_text = text;
        return {};
    }

    /// Test control: whether every call fails.
    void setUnavailable(bool unavailable) noexcept { m_unavailable = unavailable; }

private:
    std::string m_text;
    bool m_unavailable = false;
};

} // namespace coil::platform::testing
