// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "archives.h"
#include "testutil.h"

#include "core/config.h"
#include "core/preferences.h"
#include "core/thumbnails.h"
#include "model/foldermodel.h"
#include "views/gridview.h"
#include "views/style.h"
#include "model/foldersizecache.h"
#include "ops/operations.h"

#include "base/dbus.h"
#include "base/process.h"
#include "base/url.h"
#include "cutefish/files/thumbnails/thumbnail_cache.h"
#include "ui/application.h"
#include "ui/clipboard.h"
#include "ui/drag.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>

#include <unistd.h>

using namespace cutefish;
using fm::FolderModel;
using fmtest::runUntil;
using fmtest::TemporaryDir;
using fmtest::writeFile;

extern ui::Application* s_app;

static base::EventLoop& loop()
{
    return s_app->loop();
}

static std::vector<std::string> names(const FolderModel& folder)
{
    std::vector<std::string> result;
    for (int row = 0; row < folder.count(); ++row)
        result.push_back(folder.item(row)->name);
    return result;
}

static bool ready(const FolderModel& folder)
{
    return folder.status() == FolderModel::Status::Ready;
}

static std::string url(const std::string& path)
{
    return base::url::fromLocalFile(path);
}

class ThumbnailQueueTest : public testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(directory.isValid());
        files::internal::setThumbnailCacheRoot(directory.filePath("cache"));
        ui::Bitmap image(32, 32, ui::Bitmap::Format::Argb32Premultiplied);
        image.fill(0xff22aa44);
        ASSERT_TRUE(image.savePng(directory.filePath("sample.png")));
    }

    void TearDown() override { files::internal::setThumbnailCacheRoot({}); }

    TemporaryDir directory;
};

TEST_F(ThumbnailQueueTest, DropsRecycledRowsAndKeepsOtherViewers)
{
    const auto path = directory.filePath("sample.png");
    const auto skipped = directory.filePath("skipped.png");
    std::filesystem::copy_file(path, skipped);

    auto unexpected = [](const ui::Bitmap&) { ADD_FAILURE() << "Recycled row received a thumbnail"; };
    auto discarded = fm::thumbnails::load(skipped, 1, 64, 64, unexpected);
    auto first = fm::thumbnails::load(path, 1, 64, 64, unexpected);
    bool done = false;
    auto second = fm::thumbnails::load(path, 1, 64, 64, [&](const ui::Bitmap& image) {
        EXPECT_EQ(image.pixel(0, 0), 0xff22aa44u);
        done = true;
    });
    discarded.reset();
    first.reset();
    ASSERT_TRUE(runUntil(loop(), [&] { return done; }));
    EXPECT_TRUE(files::ThumbnailCache::self()->hasCachedThumbnail(path, {64, 64}));
    EXPECT_FALSE(files::ThumbnailCache::self()->hasCachedThumbnail(skipped, {64, 64}));
}

TEST_F(ThumbnailQueueTest, LargeThumbnailsAreEvictedByBytes)
{
    const auto path = directory.filePath("sample.png");
    for (int i = 0; i < 14; ++i) {
        bool done = false;
        auto request = fm::thumbnails::load(path, i, 1024, 1024, [&](const ui::Bitmap& image) {
            EXPECT_EQ(image.size(), base::Size(1024, 1024));
            done = true;
        });
        ASSERT_TRUE(runUntil(loop(), [&] { return done; }));
    }
    std::filesystem::remove(path);
    EXPECT_TRUE(fm::thumbnails::cached(path, 0, 1024, 1024).isNull());
    EXPECT_FALSE(fm::thumbnails::cached(path, 13, 1024, 1024).isNull());
}

TEST(FolderModelTest, NamesSortNumerically)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    for (const char* name : {"img10.png", "img2.png", "img1.png", "img100.png", "Img3.png"})
        ASSERT_TRUE(writeFile(directory.filePath(name)));
    const std::vector<std::string> expected = {"img1.png", "img2.png", "Img3.png", "img10.png", "img100.png"};

    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 5; }));
    EXPECT_EQ(names(folder), expected);

    std::vector<std::string> reversed(expected.rbegin(), expected.rend());
    folder.setSortDesc(true);
    EXPECT_TRUE(runUntil(loop(), [&] { return names(folder) == reversed; }));
}

// A bundle with an icon file shows it; one whose icon is only in its asset
// catalog asks for a thumbnail.
TEST(FolderModelTest, OnlyBundlesWithoutAnIconFileShowThumbnails)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const std::string plist = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>"
                              "<key>CFBundleIconFile</key><string>AppIcon</string>"
                              "<key>CFBundleIconName</key><string>AppIcon</string></dict></plist>\n";
    std::filesystem::create_directories(directory.filePath("Editor.app/Contents/Resources"));
    std::filesystem::create_directories(directory.filePath("Catalog.app/Contents"));
    ASSERT_TRUE(writeFile(directory.filePath("Editor.app/Contents/Info.plist"), plist));
    ASSERT_TRUE(writeFile(directory.filePath("Editor.app/Contents/Resources/AppIcon.icns"), "icns"));
    ASSERT_TRUE(writeFile(directory.filePath("Catalog.app/Contents/Info.plist"), plist));

    const bool cutefish = fm::isCutefishSystem();
    fm::setCutefishSystem(true);
    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 2; }));
    fm::setCutefishSystem(cutefish);
    ASSERT_TRUE(folder.item(0)->isBundle && folder.item(1)->isBundle);
    EXPECT_EQ(folder.item(0)->iconName, fm::kBundleIconFallback);
    EXPECT_EQ(folder.showsThumbnail(0), fm::thumbnails::canThumbnail("application/x-apple-app"));
    EXPECT_FALSE(folder.showsThumbnail(1));
}

// A disk image's folder puts each icon's centre where its layout says, under
// the bars, and the icons it does not place below them.
TEST(FolderModelTest, AnArrangedGridPlacesIconsByTheirCentres)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    for (const char* name : {"Applications", "Editor", "Read Me"})
        ASSERT_TRUE(writeFile(directory.filePath(name)));

    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 3; }));

    ui::Window window;
    auto content = std::make_unique<fm::FolderGridView>(folder);
    fm::FolderGridView& view = *content;
    window.setContentView(std::move(content));
    window.resize({640, 480});
    window.show();
    view.setTopInset(40);
    auto arranged = std::make_shared<fm::ArrangedFolder>();
    arranged->layout.iconSize = 128;
    arranged->layout.positions = {{"Editor", {160, 190}}, {"Applications", {480, 190}}};
    view.setArrangement(arranged);
    EXPECT_EQ(view.iconSize(), 128);

    const auto centre = [&](int index) {
        const ui::RectF cell = view.cellRect(index);
        return ui::PointF {cell.x + cell.width / 2, cell.y + 6 + 64};
    };
    // Sorted by name: Applications, Editor, Read Me.
    window.grab();
    EXPECT_EQ(centre(0).x, 480);
    EXPECT_EQ(centre(0).y, 40 + 190);
    EXPECT_EQ(centre(1).x, 160);
    EXPECT_GE(view.cellRect(2).y, view.cellRect(0).bottom());

    // The names at the stored text size: two lines of it under the icons.
    auto larger = std::make_shared<fm::ArrangedFolder>(*arranged);
    larger->layout.textSize = 16;
    view.setArrangement(larger);
    window.grab();
    EXPECT_DOUBLE_EQ(view.cellHeight(), 128 + fm::style::fontHeight(16) * 2 + 24);
    EXPECT_EQ(centre(1).x, 160);

    // Beside the icons: the icon's centre where the layout says, the name
    // after it, two lines high at most.
    auto beside = std::make_shared<fm::ArrangedFolder>(*larger);
    beside->layout.labelOnBottom = false;
    view.setArrangement(beside);
    window.grab();
    EXPECT_EQ(view.cellRect(1).x + 12 + 64, 160);
    EXPECT_EQ(view.cellRect(1).width, 128 + 24 + 104);
    EXPECT_DOUBLE_EQ(view.cellHeight(), std::max(128.0, fm::style::fontHeight(16) * 2) + 12);

    // Back to the grid: the preference's size again.
    view.setArrangement(nullptr);
    EXPECT_EQ(view.iconSize(), fm::Preferences::instance().gridIconSize());
    window.grab();
    EXPECT_EQ(view.cellRect(0).y, view.topMargin());
}

// The desktop and every folder window show hidden files or none together.
TEST(FolderModelTest, HiddenFilesFollowOneSetting)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(writeFile(directory.filePath(".hidden")));
    ASSERT_TRUE(writeFile(directory.filePath("shown")));
    fm::Preferences::instance().setShowHiddenFiles(false);

    FolderModel folder;
    folder.setUrl(directory.path());
    FolderModel desktop(nullptr, true);
    desktop.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && ready(desktop) && folder.count() == 1; }));

    folder.setShowHiddenFiles(true);
    EXPECT_TRUE(desktop.showHiddenFiles());
    EXPECT_TRUE(fm::Preferences::instance().showHiddenFiles());
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.count() == 2 && desktop.count() == 2; }));

    desktop.setShowHiddenFiles(false);
    EXPECT_FALSE(folder.showHiddenFiles());
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.count() == 1 && desktop.count() == 1; }));
}

// A refresh merges changes into the rows: what did not change keeps its item.
TEST(FolderModelTest, RefreshKeepsUnchangedItems)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::map<std::string, std::string> expected;
    for (int i = 0; i < 800; ++i) {
        char name[16];
        std::snprintf(name, sizeof(name), "%04d.txt", i);
        expected[name] = std::to_string(i);
        ASSERT_TRUE(writeFile(directory.filePath(name), expected[name]));
    }

    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == int(expected.size()); }, 15000));

    for (int round = 0; round < 3; ++round) {
        std::map<std::string, fm::FileItemPtr> previous;
        for (int row = 0; row < folder.count(); ++row)
            previous[folder.item(row)->name] = folder.item(row);

        std::vector<std::string> keys;
        for (const auto& [name, contents] : expected)
            keys.push_back(name);
        std::map<std::string, bool> changed;
        for (size_t i = 0; i < keys.size(); ++i) {
            const std::string& name = keys[i];
            if ((round == 0 && i < 300) || (round > 0 && i % 3 == 0)) {
                std::filesystem::remove(directory.filePath(name));
                expected.erase(name);
            } else if (i % 5 == 0) {
                expected[name] += "-updated";
                changed[name] = true;
                ASSERT_TRUE(writeFile(directory.filePath(name), expected[name]));
            }
        }
        for (int i = 0; i < 270; ++i) {
            char name[32];
            std::snprintf(name, sizeof(name), "new-%d-%04d.txt", round, i);
            expected[name] = std::string(size_t(i % 31 + 1), 'x');
            ASSERT_TRUE(writeFile(directory.filePath(name), expected[name]));
        }

        bool completed = false;
        const base::Subscription subscription = folder.listingCompleted.connect([&] { completed = true; });
        folder.refresh();
        ASSERT_TRUE(runUntil(loop(), [&] { return completed && ready(folder) && folder.count() == int(expected.size()); },
                             15000));

        int row = 0;
        for (const auto& [name, contents] : expected) {
            const fm::FileItemPtr item = folder.item(row);
            ASSERT_EQ(item->name, name);
            EXPECT_EQ(item->size, contents.size());
            EXPECT_EQ(folder.rowForUrl(url(directory.filePath(name))), row);
            const auto before = previous.find(name);
            // Unchanged files keep their item, so views keep what they made for it.
            if (before != previous.end() && !changed.count(name))
                EXPECT_EQ(before->second, item) << name;
            ++row;
        }
    }
}

TEST(FolderModelTest, SortingKeepsTheSelection)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    for (const char* name : {"a.txt", "b.txt", "c.txt", "d.txt"})
        ASSERT_TRUE(writeFile(directory.filePath(name)));

    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 4; }));
    folder.setSelected(folder.rowForUrl(url(directory.filePath("b.txt"))));
    folder.toggleSelected(folder.rowForUrl(url(directory.filePath("d.txt"))));

    folder.setSortDesc(true);
    ASSERT_TRUE(runUntil(loop(), [&] { return folder.item(0)->name == "d.txt"; }));
    std::vector<std::string> selected = folder.selectedUrls();
    std::sort(selected.begin(), selected.end());
    EXPECT_EQ(selected, (std::vector<std::string> {url(directory.filePath("b.txt")), url(directory.filePath("d.txt"))}));
}

TEST(FolderModelTest, SearchingClearsTheSelection)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    for (const char* name : {"a.txt", "b.txt"})
        ASSERT_TRUE(writeFile(directory.filePath(name)));

    FolderModel folder;
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 2; }));
    folder.setSelected(folder.rowForUrl(url(directory.filePath("a.txt"))));
    ASSERT_EQ(folder.selectedPath(), directory.filePath("a.txt"));

    int changes = 0;
    const base::Subscription subscription = folder.selectionChanged.connect([&] { ++changes; });
    folder.setSearchText("b");
    EXPECT_GT(changes, 0);
    EXPECT_TRUE(folder.selectedPath().empty());
}

TEST(FolderModelTest, OpeningAFileShowsItsFolder)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(writeFile(directory.filePath("file.txt")));

    FolderModel folder;
    folder.setUrl(directory.filePath("file.txt"));
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 1; }));
    EXPECT_EQ(folder.resolvedUrl(), url(directory.path()));
    EXPECT_FALSE(folder.canGoBack());

    std::vector<std::string> errors;
    const base::Subscription subscription
            = folder.notification.connect([&](const std::string& message) { errors.push_back(message); });
    folder.setUrl(directory.filePath("missing"));
    EXPECT_TRUE(runUntil(loop(), [&] { return !errors.empty(); }));
}

// It is tried again every other second for as long as it is open.
TEST(FolderModelTest, UnreadableFolderIsReportedOnce)
{
    if (::geteuid() == 0)
        GTEST_SKIP() << "root reads every folder";
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const std::string path = directory.filePath("locked");
    std::filesystem::create_directory(path);
    ASSERT_TRUE(writeFile(path + "/file.txt"));
    std::filesystem::permissions(path, std::filesystem::perms::none);

    FolderModel folder;
    std::map<std::string, int> messages;
    const base::Subscription subscription
            = folder.notification.connect([&](const std::string& message) { ++messages[message]; });
    const auto denied = [&] {
        const auto found = messages.find("Permission denied: " + path);
        return found == messages.end() ? 0 : found->second;
    };
    folder.setUrl(path);
    fmtest::runFor(loop(), 4500);
    EXPECT_EQ(denied(), 1);
    for (const auto& [message, times] : messages)
        EXPECT_EQ(times, 1) << message;

    // Asked for again, it says so again.
    folder.refresh();
    EXPECT_TRUE(runUntil(loop(), [&] { return denied() == 2; }));

    // Readable again, it is listed without being asked; locked again, it is news.
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    EXPECT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 1; }));
    std::filesystem::permissions(path, std::filesystem::perms::none);
    EXPECT_TRUE(runUntil(loop(), [&] { return denied() == 3; }));
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
}

// A launcher outside the application folders, such as one on the desktop,
// asks before it runs instead of opening as text.
TEST(FolderModelTest, LauncherOutsideApplicationFoldersAsksToRun)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(writeFile(directory.filePath("game.desktop"),
                          "[Desktop Entry]\nType=Application\nName=Game\nExec=true\n"));

    struct Host : fm::FolderModelHost
    {
        std::vector<std::string> launches;
        void openFolders(const std::vector<std::string>&) override {}
        void showProperties(const fm::FileItemList&) override {}
        void showOpenWith(const std::string&) override {}
        void confirmDelete(const std::vector<std::string>&) override {}
        void confirmEmptyTrash() override {}
        void confirmLaunch(const std::string& path) override { launches.push_back(path); }
        void notify(const std::string&) override {}
    } host;

    FolderModel folder(&host);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 1; }));
    ASSERT_EQ(folder.item(0)->mimeType, "application/x-desktop");

    folder.setSelected(0);
    folder.openSelected();
    EXPECT_EQ(host.launches, std::vector<std::string> {directory.filePath("game.desktop")});
}

TEST(FolderModelTest, BackAndForwardKeepViewPositions)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::filesystem::create_directories(directory.filePath("a/b"));
    const std::string root = url(directory.path());
    const std::string a = url(directory.filePath("a"));
    const std::string b = url(directory.filePath("a/b"));

    FolderModel folder;
    int leaves = 0;
    const base::Subscription subscription
            = folder.aboutToLeaveFolder.connect([&] { folder.setViewPosition(++leaves * 100); });

    folder.setUrl(root);
    EXPECT_TRUE(std::isnan(folder.viewPosition()));
    folder.setUrl(a);
    folder.setUrl(b);

    folder.goBack();
    EXPECT_EQ(folder.resolvedUrl(), a);
    EXPECT_TRUE(folder.canGoBack());
    EXPECT_TRUE(folder.canGoForward());
    EXPECT_EQ(folder.viewPosition(), 300.0);

    folder.goBack();
    EXPECT_EQ(folder.resolvedUrl(), root);
    EXPECT_FALSE(folder.canGoBack());
    EXPECT_EQ(folder.viewPosition(), 200.0);

    folder.goForward();
    EXPECT_EQ(folder.resolvedUrl(), a);
    EXPECT_EQ(folder.viewPosition(), 500.0);
    folder.goForward();
    EXPECT_EQ(folder.resolvedUrl(), b);
    EXPECT_FALSE(folder.canGoForward());
    EXPECT_EQ(folder.viewPosition(), 400.0);

    folder.goBack();
    folder.setUrl(root);
    EXPECT_FALSE(folder.canGoForward());
    EXPECT_TRUE(std::isnan(folder.viewPosition()));
}

TEST(FolderModelTest, BackForwardAndUpRestoreTheSelection)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::filesystem::create_directories(directory.filePath("a/b"));
    std::filesystem::create_directories(directory.filePath("c"));
    ASSERT_TRUE(writeFile(directory.filePath("a/file.txt")));
    const std::string root = url(directory.path());
    const std::string a = url(directory.filePath("a"));
    const std::string b = url(directory.filePath("a/b"));
    const std::string file = url(directory.filePath("a/file.txt"));
    using Urls = std::vector<std::string>;

    FolderModel folder;
    folder.setUrl(root);
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.rowForUrl(a) >= 0; }));
    folder.setSelected(folder.rowForUrl(a));
    folder.setUrl(a);
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.rowForUrl(b) >= 0; }));
    folder.setSelected(folder.rowForUrl(b));
    folder.setUrl(b);
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder); }));

    folder.goBack();
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.selectedUrls() == Urls {b}; }));
    folder.clearSelection();
    ASSERT_TRUE(runUntil(loop(), [&] { return folder.rowForUrl(file) >= 0; }));
    folder.setSelected(folder.rowForUrl(file));

    folder.goBack();
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.selectedUrls() == Urls {a}; }));

    folder.goForward();
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.selectedUrls() == Urls {file}; }));

    folder.goForward();
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.resolvedUrl() == b; }));
    folder.up();
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.resolvedUrl() == a; }));
    EXPECT_TRUE(runUntil(loop(), [&] { return folder.selectedUrls() == Urls {b}; }));
}

// The menus follow the selection: a file, a folder, and the folder itself.
TEST(FolderModelTest, ContextMenuActionsFollowTheSelection)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(writeFile(directory.filePath("notes.txt")));
    std::filesystem::create_directories(directory.filePath("folder"));

    FolderModel folder;
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 2; }));

    folder.setSelected(folder.rowForUrl(url(directory.filePath("notes.txt"))));
    folder.prepareContextMenu();
    EXPECT_TRUE(folder.action("open").visible);
    EXPECT_TRUE(folder.action("openWith").visible);
    EXPECT_TRUE(folder.action("copy").enabled);
    EXPECT_TRUE(folder.action("rename").visible);
    EXPECT_EQ(folder.action("compress").text, "Compress “notes.txt”");
    EXPECT_FALSE(folder.action("pasteInto").visible);

    folder.clearSelection();
    folder.setSelected(folder.rowForUrl(url(directory.filePath("folder"))));
    folder.prepareContextMenu();
    EXPECT_FALSE(folder.action("open").visible);
    EXPECT_FALSE(folder.action("openWith").visible);
    EXPECT_TRUE(folder.action("pasteInto").visible);

    folder.setSelected(folder.rowForUrl(url(directory.filePath("notes.txt"))));
    folder.prepareContextMenu();
    EXPECT_FALSE(folder.action("pasteInto").visible);

    folder.clearSelection();
    folder.prepareContextMenu();
    EXPECT_TRUE(folder.action("newFolder").enabled);
    EXPECT_TRUE(folder.action("newTextFile").visible);
}


// The clipboard's URLs while it holds a cut; empty otherwise.
static std::vector<std::string> cutUrls()
{
    const auto types = ui::Clipboard::mimeTypes();
    if (std::find(types.begin(), types.end(), "application/x-cutefish-cutselection") == types.end())
        return {};
    std::vector<std::string> urls;
    ui::Clipboard::requestData("text/uri-list", [&](std::optional<std::string> data) {
        ui::MimeData mime;
        mime.setData("text/uri-list", data.value_or(""));
        urls = mime.urls();
    });
    return urls;
}

// Cuts the named files of the source and pastes them into the destination;
// the move it submitted.
static fm::OperationTaskPtr cutAndPaste(FolderModel& source, const std::vector<std::string>& names,
                                        FolderModel& destination)
{
    source.clearSelection();
    for (const std::string& name : names)
        source.setSelected(source.rowForUrl(url(source.rootItem().path + "/" + name)));
    source.prepareContextMenu();
    source.cut();

    fm::OperationTaskPtr move;
    const base::Subscription added = fm::OperationsClient::instance().taskAdded.connect(
            [&](fm::OperationTaskPtr task) { move = task; });
    destination.paste();
    runUntil(loop(), [&] { return move != nullptr; });
    return move;
}

// A cut stays until its move is done: one that fails leaves it whole.
// A rename that failed leaves no expectation behind: the file whose name it
// asked for keeps its own row when the old file goes later.
TEST(FolderModelTest, FailedRenameLeavesTheTakenNameAlone)
{
    TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(writeFile(directory.filePath("a")));
    ASSERT_TRUE(writeFile(directory.filePath("z")));

    FolderModel folder;
    folder.setSortMode(fm::Preferences::Name);
    folder.setSortDesc(false);
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 2; }));

    bool failed = false;
    const base::Subscription renameFailed =
            folder.renameFailed.connect([&](const std::string&, const std::string&) { failed = true; });
    // The test bus has no operations daemon, so the rename fails.
    folder.rename(folder.rowForUrl(url(directory.filePath("a"))), "z");
    ASSERT_TRUE(runUntil(loop(), [&] { return failed; }));
    EXPECT_EQ(folder.displayName(folder.rowForUrl(url(directory.filePath("a")))), "a");

    std::vector<std::string> removed;
    const base::Subscription changed = folder.rowsChanged.connect([&](const fm::ContentsChange& change) {
        removed.insert(removed.end(), change.removed.begin(), change.removed.end());
    });
    std::filesystem::remove(directory.filePath("a"));
    ASSERT_TRUE(runUntil(loop(), [&] { return folder.count() == 1; }));
    EXPECT_EQ(removed, std::vector<std::string> {url(directory.filePath("a"))});
    EXPECT_EQ(names(folder), std::vector<std::string> {"z"});
}

TEST(FolderModelTest, FailedMoveKeepsTheCut)
{
    TemporaryDir from;
    TemporaryDir to;
    ASSERT_TRUE(writeFile(from.filePath("a")));
    FolderModel source;
    source.setUrl(from.path());
    FolderModel destination;
    destination.setUrl(to.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(source) && source.count() == 1 && ready(destination); }));

    // The test bus has no operations daemon, so the move fails.
    const fm::OperationTaskPtr move = cutAndPaste(source, {"a"}, destination);
    ASSERT_TRUE(move);
    ASSERT_TRUE(runUntil(loop(), [&] { return move->isFinished(); }));
    EXPECT_NE(move->error(), 0);
    EXPECT_EQ(cutUrls(), std::vector<std::string> {url(from.filePath("a"))});
    ui::Clipboard::clear();
}

// A move cancelled at a conflict leaves the cut holding what it did not
// move; one that succeeds clears it.
TEST(FolderModelTest, CutFollowsWhatTheMoveLeft)
{
    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop());
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop(), [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    TemporaryDir from;
    TemporaryDir to;
    TemporaryDir other;
    ASSERT_TRUE(writeFile(from.filePath("a"), "a"));
    ASSERT_TRUE(writeFile(from.filePath("b"), "new b"));
    ASSERT_TRUE(writeFile(to.filePath("b"), "old b"));
    FolderModel source;
    source.setUrl(from.path());
    FolderModel destination;
    destination.setUrl(to.path());
    FolderModel elsewhere;
    elsewhere.setUrl(other.path());
    ASSERT_TRUE(runUntil(loop(), [&] {
        return ready(source) && source.count() == 2 && ready(destination) && ready(elsewhere);
    }));

    const fm::OperationTaskPtr cancelled = cutAndPaste(source, {"a", "b"}, destination);
    ASSERT_TRUE(cancelled);
    ASSERT_TRUE(runUntil(loop(), [&] { return cancelled->waitingForConflict(); }));
    EXPECT_EQ(cutUrls().size(), 2u);
    cancelled->cancel();
    ASSERT_TRUE(runUntil(loop(), [&] { return cancelled->isFinished(); }));
    EXPECT_TRUE(std::filesystem::exists(to.filePath("a")));
    EXPECT_EQ(cutUrls(), std::vector<std::string> {url(from.filePath("b"))});

    fm::OperationTaskPtr moved;
    const base::Subscription added = fm::OperationsClient::instance().taskAdded.connect(
            [&](fm::OperationTaskPtr task) { moved = task; });
    elsewhere.paste();
    ASSERT_TRUE(runUntil(loop(), [&] { return moved && moved->isFinished(); }));
    EXPECT_EQ(moved->error(), 0);
    EXPECT_TRUE(std::filesystem::exists(other.filePath("b")));
    EXPECT_TRUE(ui::Clipboard::mimeTypes().empty());

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

// A renamed file stays selected under its new name.
TEST(FolderModelTest, RenameKeepsTheSelection)
{
    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop());
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop(), [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    TemporaryDir directory;
    ASSERT_TRUE(writeFile(directory.filePath("a")));
    ASSERT_TRUE(writeFile(directory.filePath("b")));
    FolderModel folder;
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 2; }));

    folder.setSelected(folder.rowForUrl(url(directory.filePath("a"))));
    folder.rename(folder.rowForUrl(url(directory.filePath("a"))), "c");
    ASSERT_TRUE(runUntil(loop(), [&] { return folder.rowForUrl(url(directory.filePath("c"))) >= 0; }));
    EXPECT_EQ(folder.selectedUrls(), std::vector<std::string> {url(directory.filePath("c"))});
    EXPECT_TRUE(folder.isSelected(folder.rowForUrl(url(directory.filePath("c")))));

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

// Files dropped in from another folder are selected once they show.
TEST(FolderModelTest, DroppedFilesAreSelected)
{
    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop());
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop(), [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    TemporaryDir from;
    TemporaryDir to;
    ASSERT_TRUE(writeFile(from.filePath("a")));
    ASSERT_TRUE(writeFile(to.filePath("b")));
    FolderModel destination;
    destination.setUrl(to.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(destination) && destination.count() == 1; }));

    destination.drop({url(from.filePath("a"))}, -1, ui::MoveAction, 10, 10);
    ASSERT_TRUE(runUntil(loop(), [&] { return destination.count() == 2; }));
    ASSERT_TRUE(runUntil(loop(), [&] { return !destination.selectedRows().empty(); }));
    EXPECT_EQ(destination.selectedUrls(), std::vector<std::string> {url(to.filePath("a"))});

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

// An archive opened from elsewhere extracts as soon as its folder's page
// opens, before the listing is done, and ends with what it held selected.
TEST(FolderModelTest, ExtractsArchiveByPathAndSelectsResult)
{
    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop());
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop(), [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    TemporaryDir directory;
    ASSERT_TRUE(fmtest::writeArchive(directory.filePath("bundle.zip"), "zip", {{"demo/a.txt", "alpha"}}));
    ASSERT_TRUE(writeFile(directory.filePath("notes.txt")));
    EXPECT_TRUE(FolderModel::isArchiveFile(directory.filePath("bundle.zip")));
    EXPECT_FALSE(FolderModel::isArchiveFile(directory.filePath("notes.txt")));
    EXPECT_FALSE(FolderModel::isArchiveFile(directory.path()));

    FolderModel folder;
    folder.setUrl(directory.path());
    folder.extractArchive(directory.filePath("bundle.zip"));
    EXPECT_TRUE(folder.archiveBusy());
    ASSERT_TRUE(runUntil(loop(), [&] { return !folder.archiveBusy(); }, 10000));
    ASSERT_TRUE(runUntil(loop(), [&] { return !folder.selectedRows().empty(); }));
    EXPECT_EQ(folder.selectedUrls(), std::vector<std::string> {url(directory.filePath("demo"))});
    std::ifstream extracted(directory.filePath("demo/a.txt"));
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(extracted), std::istreambuf_iterator<char>()), "alpha");

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

// Opening any part of a split archive extracts the whole of it; an encrypted
// one asks until the password fits.
TEST(FolderModelTest, ExtractsSplitAndEncryptedArchives)
{
    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop());
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop(), [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    TemporaryDir directory;
    const std::string payload = fmtest::noise(300 * 1024);
    ASSERT_TRUE(fmtest::writeArchive(directory.filePath("data.7z"), "7zip", {{"noise.bin", payload}}));
    ASSERT_EQ(fmtest::splitFile(directory.filePath("data.7z"), 128 * 1024), 3);
    ASSERT_TRUE(fmtest::writeArchive(directory.filePath("secret.zip"), "zip", {{"a.txt", "alpha"}},
                                     "zip:encryption=aes256", "right"));

    FolderModel folder;
    folder.setUrl(directory.path());
    ASSERT_TRUE(runUntil(loop(), [&] { return ready(folder) && folder.count() == 4; }));
    const auto open = [&](const std::string& name) {
        const std::vector<std::string> listed = names(folder);
        const auto found = std::find(listed.begin(), listed.end(), name);
        ASSERT_NE(found, listed.end());
        folder.clearSelection();
        folder.setSelected(int(found - listed.begin()));
        folder.openSelected();
        EXPECT_TRUE(folder.archiveBusy());
    };

    open("data.7z.002");
    ASSERT_TRUE(runUntil(loop(), [&] { return !folder.archiveBusy(); }, 10000));
    std::ifstream extracted(directory.filePath("noise.bin"), std::ios::binary);
    EXPECT_TRUE(std::string(std::istreambuf_iterator<char>(extracted), std::istreambuf_iterator<char>()) == payload);

    open("secret.zip");
    ASSERT_TRUE(runUntil(loop(), [&] { return folder.archivePasswordId() != 0; }));
    const uint32_t first = folder.archivePasswordId();
    EXPECT_FALSE(folder.archivePasswordRetry());
    EXPECT_EQ(folder.archiveSourceName(), "secret.zip");
    folder.answerArchivePassword(first, "wrong");
    ASSERT_TRUE(runUntil(loop(), [&] {
        return folder.archivePasswordId() != 0 && folder.archivePasswordId() != first;
    }));
    EXPECT_TRUE(folder.archivePasswordRetry());
    folder.answerArchivePassword(folder.archivePasswordId(), "right");
    ASSERT_TRUE(runUntil(loop(), [&] { return !folder.archiveBusy(); }, 10000));
    std::ifstream secret(directory.filePath("a.txt"));
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(secret), std::istreambuf_iterator<char>()), "alpha");

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

TEST(FolderSizeCacheTest, RecountKeepsTheKnownCount)
{
    TemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    writeFile(dir.filePath("a.txt"));
    writeFile(dir.filePath("b.txt"));

    fm::FolderSizeCache cache;
    int announced = 0;
    const auto subscription = cache.ready.connect([&](const std::string&) { ++announced; });
    EXPECT_EQ(cache.count(dir.path()), -1);
    ASSERT_TRUE(runUntil(loop(), [&] { return announced == 1; }));
    EXPECT_EQ(cache.count(dir.path()), 2);

    writeFile(dir.filePath("c.txt"));
    cache.clear();
    EXPECT_EQ(cache.count(dir.path()), 2);
    ASSERT_TRUE(runUntil(loop(), [&] { return announced == 2; }));
    EXPECT_EQ(cache.count(dir.path()), 3);

    cache.reset();
    EXPECT_EQ(cache.count(dir.path()), -1);
}
