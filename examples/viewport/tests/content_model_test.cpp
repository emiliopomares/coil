// The content browser's model: which files are content, folder listings, and moving between
// folders without leaving the root. Each test works in a fresh folder of its own.
#include "content_model.hpp"

#include <coil/foundation/error.hpp>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace {

using coil::foundation::ErrorCode;
using viewport_demo::ContentFile;
using viewport_demo::ContentKind;
using viewport_demo::contentKindOf;
using viewport_demo::ContentNavigator;
using viewport_demo::listFolder;

/// A folder named after the running test under the system's temporary folder, emptied first and
/// removed afterwards.
class ContentFolder : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        m_root = std::filesystem::temp_directory_path() /
                 (std::string{"coil_content_"} + info->name()) / "content";
        std::error_code error;
        std::filesystem::remove_all(m_root.parent_path(), error);
        std::filesystem::create_directories(m_root);
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(m_root.parent_path(), error);
    }

    /// Creates the file `relative` (and its folders) under the root.
    void file(const std::filesystem::path& relative) const {
        std::filesystem::create_directories((m_root / relative).parent_path());
        std::ofstream{m_root / relative} << "x";
    }

    void folder(const std::filesystem::path& relative) const {
        std::filesystem::create_directories(m_root / relative);
    }

    [[nodiscard]] std::filesystem::path root() const { return std::filesystem::canonical(m_root); }

private:
    std::filesystem::path m_root;
};

[[nodiscard]] std::vector<std::string> names(const std::vector<std::filesystem::path>& paths) {
    std::vector<std::string> result;
    result.reserve(paths.size());
    for (const std::filesystem::path& path : paths) {
        result.push_back(path.filename().string());
    }
    return result;
}

[[nodiscard]] std::vector<std::string> names(const std::vector<ContentFile>& files) {
    std::vector<std::string> result;
    result.reserve(files.size());
    for (const ContentFile& file : files) {
        result.push_back(file.path.filename().string());
    }
    return result;
}

TEST(ContentKind, ImagesAreTexturesAndFbxIsFbxInAnyCase) {
    for (const char* name : {"a.png", "a.PNG", "b.jpg", "b.jpeg", "c.tga", "d.Bmp"}) {
        EXPECT_EQ(contentKindOf(name), std::optional{ContentKind::Texture}) << name;
    }
    EXPECT_EQ(contentKindOf("mesh.fbx"), std::optional{ContentKind::Fbx});
    EXPECT_EQ(contentKindOf("MESH.FBX"), std::optional{ContentKind::Fbx});
    for (const char* name : {"notes.txt", "png", "archive.png.zip", "scene.obj", "noext"}) {
        EXPECT_EQ(contentKindOf(name), std::nullopt) << name;
    }
}

TEST_F(ContentFolder, ListsSubfoldersAndOnlyContentFilesSortedByName) {
    file("b.png");
    file("A.fbx");
    file("c.JPG");
    file("readme.txt");
    file(".hidden.png");
    folder("Textures");
    folder("meshes");
    folder(".git");
    const auto listing = listFolder(root());
    ASSERT_TRUE(listing.has_value()) << listing.error().message();
    EXPECT_EQ(listing->folder, root());
    EXPECT_EQ(names(listing->subfolders), (std::vector<std::string>{"meshes", "Textures"}));
    EXPECT_EQ(names(listing->files), (std::vector<std::string>{"A.fbx", "b.png", "c.JPG"}));
    EXPECT_EQ(listing->files.front(),
              (ContentFile{.path = root() / "A.fbx", .kind = ContentKind::Fbx}));
    EXPECT_EQ(listing->files.at(1).kind, ContentKind::Texture);
}

TEST_F(ContentFolder, AFolderNamedLikeAnImageIsAFolder) {
    folder("looks.png");
    const auto listing = listFolder(root());
    ASSERT_TRUE(listing.has_value());
    EXPECT_EQ(names(listing->subfolders), (std::vector<std::string>{"looks.png"}));
    EXPECT_TRUE(listing->files.empty());
}

TEST_F(ContentFolder, ListingWhatIsNotAFolderFails) {
    file("a.png");
    EXPECT_EQ(listFolder(root() / "missing").error().code(), ErrorCode::NotFound);
    EXPECT_EQ(listFolder(root() / "a.png").error().code(), ErrorCode::NotFound);
    EXPECT_EQ(ContentNavigator::open(root() / "missing").error().code(), ErrorCode::NotFound);
}

TEST_F(ContentFolder, NavigatesIntoSubfoldersAndBackButNeverAboveTheRoot) {
    file("Textures/Wood/oak.png");
    file("Textures/stone.png");
    auto navigator = ContentNavigator::open(root());
    ASSERT_TRUE(navigator.has_value());
    EXPECT_TRUE(navigator->atRoot());
    EXPECT_EQ(navigator->location(), "content");
    EXPECT_EQ(navigator->up().error().code(), ErrorCode::InvalidArgument);

    ASSERT_TRUE(navigator->enter(root() / "Textures"));
    EXPECT_FALSE(navigator->atRoot());
    EXPECT_EQ(navigator->location(), "content/Textures");
    EXPECT_EQ(names(navigator->listing().files), (std::vector<std::string>{"stone.png"}));
    ASSERT_TRUE(navigator->enter(root() / "Textures" / "Wood"));
    EXPECT_EQ(navigator->location(), "content/Textures/Wood");

    ASSERT_TRUE(navigator->up());
    ASSERT_TRUE(navigator->up());
    EXPECT_TRUE(navigator->atRoot());
    EXPECT_EQ(navigator->up().error().code(), ErrorCode::InvalidArgument);
}

TEST_F(ContentFolder, EntersOnlyListedSubfoldersAndStaysPutOnFailure) {
    folder("Textures");
    auto navigator = ContentNavigator::open(root());
    ASSERT_TRUE(navigator.has_value());
    EXPECT_EQ(navigator->enter(root().parent_path()).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(navigator->enter(root() / "Meshes").error().code(), ErrorCode::InvalidArgument);
    // Listed, then deleted before entering.
    std::filesystem::remove(root() / "Textures");
    EXPECT_EQ(navigator->enter(root() / "Textures").error().code(), ErrorCode::NotFound);
    EXPECT_TRUE(navigator->atRoot());
}

} // namespace
