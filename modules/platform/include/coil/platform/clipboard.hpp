#pragma once

#include <coil/foundation/error.hpp>

#include <string>
#include <string_view>

namespace coil::platform {

/// Port: the desktop's clipboard, for text. Used from the UI thread.
class Clipboard {
public:
    virtual ~Clipboard() = 0;

    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;
    Clipboard(Clipboard&&) = delete;
    Clipboard& operator=(Clipboard&&) = delete;

    /// The text on the clipboard (UTF-8), empty if it holds none. Fails with Unavailable if the
    /// platform does not give it.
    [[nodiscard]] virtual Expected<std::string> text() = 0;

    /// Replaces what is on the clipboard with `text` (UTF-8, without null characters). Fails with
    /// Unavailable if the platform refuses.
    [[nodiscard]] virtual Expected<void> setText(std::string_view text) = 0;

protected:
    Clipboard() = default;
};

} // namespace coil::platform
