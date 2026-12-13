#include "content_model.hpp"

#include <coil/foundation/error.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::makeUnexpected;

[[nodiscard]] std::string lowered(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return text;
}

/// Orders paths by file name, ignoring letter case, then exactly (so the order is total).
[[nodiscard]] bool byName(const std::filesystem::path& a, const std::filesystem::path& b) {
    const std::string left = a.filename().string();
    const std::string right = b.filename().string();
    const std::string foldedLeft = lowered(left);
    const std::string foldedRight = lowered(right);
    return foldedLeft != foldedRight ? foldedLeft < foldedRight : left < right;
}

[[nodiscard]] bool isHidden(const std::filesystem::path& entry) {
    return entry.filename().string().starts_with('.');
}

} // namespace

std::optional<ContentKind> contentKindOf(const std::filesystem::path& file) {
    constexpr std::array<std::string_view, 5> kTextures{".png", ".jpg", ".jpeg", ".tga", ".bmp"};
    const std::string extension = lowered(file.extension().string());
    if (std::ranges::find(kTextures, extension) != kTextures.end()) {
        return ContentKind::Texture;
    }
    if (extension == ".fbx") {
        return ContentKind::Fbx;
    }
    return std::nullopt;
}

Expected<FolderListing> listFolder(const std::filesystem::path& folder) {
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error)) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no folder at {}", folder.string()));
    }
    FolderListing listing{.folder = folder, .subfolders = {}, .files = {}};
    std::filesystem::directory_iterator it{folder, error};
    for (; !error && it != std::filesystem::directory_iterator{}; it.increment(error)) {
        const std::filesystem::path& entry = it->path();
        if (isHidden(entry)) {
            continue;
        }
        std::error_code typeError;
        if (it->is_directory(typeError)) {
            listing.subfolders.push_back(entry);
        } else if (const std::optional<ContentKind> kind = contentKindOf(entry);
                   kind && it->is_regular_file(typeError)) {
            listing.files.push_back(ContentFile{.path = entry, .kind = *kind});
        }
    }
    if (error) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("cannot read {}: {}", folder.string(), error.message()));
    }
    std::ranges::sort(listing.subfolders, byName);
    std::ranges::sort(listing.files, byName, &ContentFile::path);
    return listing;
}

Expected<ContentNavigator> ContentNavigator::open(const std::filesystem::path& root) {
    std::error_code error;
    std::filesystem::path canonical = std::filesystem::canonical(root, error);
    if (error) {
        return makeUnexpected(ErrorCode::NotFound, std::format("no folder at {}", root.string()));
    }
    Expected<FolderListing> listing = listFolder(canonical);
    if (!listing) {
        return std::unexpected{listing.error()};
    }
    return ContentNavigator{std::move(canonical), std::move(*listing)};
}

ContentNavigator::ContentNavigator(std::filesystem::path root, FolderListing listing)
    : m_root{std::move(root)}
    , m_listing{std::move(listing)} {}

std::string ContentNavigator::location() const {
    std::filesystem::path shown = m_root.filename();
    const std::filesystem::path below = m_listing.folder.lexically_relative(m_root);
    if (!below.empty() && below != ".") {
        shown /= below;
    }
    return shown.generic_string();
}

Expected<void> ContentNavigator::enter(const std::filesystem::path& subfolder) {
    if (std::ranges::find(m_listing.subfolders, subfolder) == m_listing.subfolders.end()) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("{} is not a subfolder here", subfolder.string()));
    }
    Expected<FolderListing> listing = listFolder(subfolder);
    if (!listing) {
        return std::unexpected{listing.error()};
    }
    m_listing = std::move(*listing);
    return {};
}

Expected<void> ContentNavigator::up() {
    if (atRoot()) {
        return makeUnexpected(ErrorCode::InvalidArgument, "already at the content root");
    }
    Expected<FolderListing> listing = listFolder(m_listing.folder.parent_path());
    if (!listing) {
        return std::unexpected{listing.error()};
    }
    m_listing = std::move(*listing);
    return {};
}

} // namespace viewport_demo
