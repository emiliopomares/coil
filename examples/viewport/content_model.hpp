#pragma once

#include <coil/foundation/error.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace viewport_demo {

/// The kinds of files the content browser shows; every other file is hidden.
enum class ContentKind : std::uint8_t { Texture, Fbx };

/// Texture for .png, .jpg, .jpeg, .tga and .bmp files, Fbx for .fbx, in any letter case; nullopt
/// for anything else.
[[nodiscard]] std::optional<ContentKind> contentKindOf(const std::filesystem::path& file);

/// A file the browser shows.
struct ContentFile {
    std::filesystem::path path; ///< Absolute.
    ContentKind kind = ContentKind::Texture;

    friend bool operator==(const ContentFile&, const ContentFile&) = default;
};

/// What one folder holds, as the browser shows it.
struct FolderListing {
    std::filesystem::path folder;                  ///< Absolute.
    std::vector<std::filesystem::path> subfolders; ///< Absolute, sorted by name.
    std::vector<ContentFile> files;                ///< Content files only, sorted by name.
};

/// Lists `folder` (absolute): its subfolders and content files, sorted by name ignoring letter
/// case. Hidden entries (names starting with '.') are left out. NotFound if it is not a folder;
/// Unavailable if it cannot be read.
[[nodiscard]] coil::foundation::Expected<FolderListing>
listFolder(const std::filesystem::path& folder);

/// Moves through the folders under a root folder, never above it.
class ContentNavigator {
public:
    /// Opens `root` (made absolute and canonical). Fails as listFolder does.
    [[nodiscard]] static coil::foundation::Expected<ContentNavigator>
    open(const std::filesystem::path& root);

    [[nodiscard]] const std::filesystem::path& root() const noexcept { return m_root; }

    [[nodiscard]] const FolderListing& listing() const noexcept { return m_listing; }

    [[nodiscard]] bool atRoot() const { return m_listing.folder == m_root; }

    /// The current folder for display: the root's name, then the path below it, e.g.
    /// "content/Textures/Wood".
    [[nodiscard]] std::string location() const;

    /// Goes into `subfolder`, one of listing().subfolders. InvalidArgument for any other path;
    /// fails as listFolder does, staying where it was.
    [[nodiscard]] coil::foundation::Expected<void> enter(const std::filesystem::path& subfolder);

    /// Goes to the parent folder. InvalidArgument at the root; fails as listFolder does, staying
    /// where it was.
    [[nodiscard]] coil::foundation::Expected<void> up();

private:
    ContentNavigator(std::filesystem::path root, FolderListing listing);

    std::filesystem::path m_root;
    FolderListing m_listing;
};

} // namespace viewport_demo
