// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "core/drop.h"
#include "desktop/desktopview.h"
#include "desktop/desktopwindow.h"
#include "model/foldermodel.h"
#include "model/places.h"
#include "ops/operations.h"
#include "views/folderwindow.h"

#include "base/dbus.h"
#include "base/process.h"
#include "base/url.h"
#include "ui/application.h"
#include "ui/clipboard.h"
#include "ui/drag.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace cutefish;
using fmtest::runUntil;
using fmtest::TemporaryDir;

extern ui::Application* s_app;

namespace {

class WindowHost : public fm::FileManagerHost
{
public:
    fm::FolderWindow* openFolderWindow(const fm::FolderPage::Start&, ui::Window*) override { return nullptr; }
    void openFolders(const std::vector<std::string>&) override {}
    void showProperties(const fm::FileItemList&, ui::Window*) override {}
    void showOpenWith(const std::string&, ui::Window*) override {}
    void confirmDelete(const std::vector<std::string>&, ui::Window*) override {}
    void confirmEmptyTrash(ui::Window*) override {}
    void confirmLaunch(const std::string&, ui::Window*) override {}
    void windowClosed(fm::FolderWindow*) override {}
};

// Another program's drag of files, with the action the compositor picked.
class FileOffer final : public ui::DropOffer
{
public:
    FileOffer(std::vector<std::string> urls, uint32_t actions)
        : m_urls(std::move(urls))
        , m_actions(actions)
    {
    }

    const std::vector<std::string>& mimeTypes() const override { return m_types; }
    uint32_t sourceActions() const override { return m_actions; }
    uint32_t action() const override { return picked; }

    void read(const std::string&, std::function<void(std::string data)> done) override
    {
        ui::MimeData mime;
        mime.setUrls(m_urls);
        const std::string* data = mime.data("text/uri-list");
        done(data ? *data : std::string());
    }

    uint32_t picked = ui::NoAction;

private:
    std::vector<std::string> m_types {"text/uri-list"};
    std::vector<std::string> m_urls;
    uint32_t m_actions;
};

// A directory on another file system than the temporary directory's.
class OtherVolumeDir
{
public:
    OtherVolumeDir()
    {
        std::string pattern = "/dev/shm/fmtest-XXXXXX";
        struct stat here;
        struct stat there;
        if (!::mkdtemp(pattern.data()))
            return;
        m_path = pattern;
        if (::stat(std::filesystem::temp_directory_path().c_str(), &here) == 0
            && ::stat(m_path.c_str(), &there) == 0 && here.st_dev != there.st_dev)
            m_otherVolume = true;
    }

    ~OtherVolumeDir()
    {
        std::error_code error;
        if (!m_path.empty())
            std::filesystem::remove_all(m_path, error);
    }

    bool isValid() const { return m_otherVolume; }
    std::string filePath(const std::string& name) const { return m_path + "/" + name; }

private:
    std::string m_path;
    bool m_otherVolume = false;
};

} // namespace

static std::string url(const std::string& path)
{
    return base::url::fromLocalFile(path);
}

static bool exists(const std::string& path)
{
    return std::filesystem::exists(path);
}

static constexpr uint32_t kCopyOrMove = ui::CopyAction | ui::MoveAction;

TEST(DropTest, TrashItemsUseFileOperations)
{
    FileOffer offer({"trash:/home/photo.png"}, kCopyOrMove);
    auto drop = fm::Drop::read(offer);
    EXPECT_TRUE(drop->local());
    EXPECT_EQ(drop->urls, std::vector<std::string> {"trash:/home/photo.png"});
}

TEST(DropTest, FolderPrefersAMoveWithinItsVolumeAndACopyToAnother)
{
    TemporaryDir target;
    TemporaryDir same;
    OtherVolumeDir other;
    if (!other.isValid())
        GTEST_SKIP() << "no second file system at /dev/shm";
    ASSERT_TRUE(fmtest::writeFile(same.filePath("a")));
    ASSERT_TRUE(fmtest::writeFile(other.filePath("b")));
    fm::FolderModel folder;
    folder.setUrl(target.path());
    ASSERT_TRUE(runUntil(s_app->loop(), [&] { return folder.status() == fm::FolderModel::Status::Ready; }));

    const std::string a = url(same.filePath("a"));
    const std::string b = url(other.filePath("b"));
    const uint32_t all = kCopyOrMove | ui::AskAction;
    EXPECT_EQ(folder.dropActions({a}, -1, all), ui::dropActions(kCopyOrMove, ui::MoveAction));
    EXPECT_EQ(folder.dropActions({b}, -1, all), ui::dropActions(kCopyOrMove, ui::CopyAction));
    EXPECT_EQ(folder.dropActions({a, b}, -1, all), ui::dropActions(kCopyOrMove, ui::CopyAction));
    // Where the volume cannot be told, a copy.
    EXPECT_EQ(folder.dropActions({url(same.filePath("missing"))}, -1, all),
              ui::dropActions(kCopyOrMove, ui::CopyAction));
    EXPECT_EQ(folder.dropActions({"https://example.com/page"}, -1, all), ui::dropActions(kCopyOrMove, ui::CopyAction));
    // A source allowing one action gets that one wherever it goes.
    EXPECT_EQ(folder.dropActions({b}, -1, ui::MoveAction), ui::dropActions(ui::MoveAction, ui::MoveAction));
    EXPECT_EQ(folder.dropActions({a}, -1, ui::CopyAction), ui::dropActions(ui::CopyAction, ui::CopyAction));
    EXPECT_EQ(folder.dropActions({a}, -1, ui::AskAction), uint32_t(ui::NoAction));
    // Refused as before: the folder the files are in already.
    EXPECT_EQ(folder.dropActions({url(target.filePath("c"))}, -1, all), uint32_t(ui::NoAction));
}

TEST(DropTest, PlacesRowsPreferAMoveWithinTheirVolumeAndTheTrashOnlyMoves)
{
    TemporaryDir config;
    TemporaryDir target;
    TemporaryDir same;
    OtherVolumeDir other;
    if (!other.isValid())
        GTEST_SKIP() << "no second file system at /dev/shm";
    const std::string settings = config.filePath("filemanager.conf");
    ASSERT_TRUE(fmtest::writeFile(settings, "[Sidebar]\nfavorites=\n"));
    ASSERT_TRUE(fmtest::writeFile(same.filePath("a")));
    ASSERT_TRUE(fmtest::writeFile(other.filePath("b")));
    fm::PlacesModel places(false, settings);
    ASSERT_TRUE(places.addFavorites({url(target.path())}, 0));
    const int trash = places.favoriteCount();
    ASSERT_TRUE(places.at(trash).url.starts_with("trash:"));

    const std::string a = url(same.filePath("a"));
    const std::string b = url(other.filePath("b"));
    const uint32_t all = kCopyOrMove | ui::AskAction;
    EXPECT_EQ(places.dropActions({a}, 0, all), ui::dropActions(kCopyOrMove, ui::MoveAction));
    EXPECT_EQ(places.dropActions({b}, 0, all), ui::dropActions(kCopyOrMove, ui::CopyAction));
    EXPECT_EQ(places.dropActions({b}, 0, ui::MoveAction), ui::dropActions(ui::MoveAction, ui::MoveAction));
    EXPECT_EQ(places.dropActions({a}, 0, ui::CopyAction), ui::dropActions(ui::CopyAction, ui::CopyAction));
    EXPECT_EQ(places.dropActions({b}, trash, all), uint32_t(ui::MoveAction));
    EXPECT_EQ(places.dropActions({b}, trash, ui::CopyAction), uint32_t(ui::NoAction));
}

// Dropped on the desktop: a move within the volume and a copy to another
// with no key held, and whatever the keys picked otherwise.
TEST(DropTest, DesktopDropTakesTheDefaultOrThePickedAction)
{
    base::EventLoop& loop = s_app->loop();
    TemporaryDir target;
    TemporaryDir same;
    OtherVolumeDir other;
    if (!other.isValid())
        GTEST_SKIP() << "no second file system at /dev/shm";
    for (const char* name : {"a1", "a2"})
        ASSERT_TRUE(fmtest::writeFile(same.filePath(name)));
    for (const char* name : {"b1", "b2"})
        ASSERT_TRUE(fmtest::writeFile(other.filePath(name)));

    fm::OperationsClient::instance();
    base::Process daemon;
    ASSERT_TRUE(daemon.start(FILEMANAGER_DAEMON));
    auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop);
    ASSERT_TRUE(bus);
    const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                    "org.cutefish.FileOperations.Manager1");
    ASSERT_TRUE(runUntil(loop, [&] { return manager.call("CanUndo").value<bool>().has_value(); }));

    WindowHost host;
    fm::DesktopWindow desktop(nullptr, host);
    fm::FolderModel& model = desktop.model();
    model.setUrl(url(target.path()));
    desktop.window()->resize({1280, 800});
    desktop.window()->show();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready; }));
    desktop.window()->grab();
    fm::DesktopGridView& view = *desktop.view();
    ASSERT_GT(view.columns(), 6);

    int cell = 2;
    const auto dropOn = [&](const std::string& path, uint32_t picked, uint32_t* answer) {
        const ui::RectF rect = view.cellRect(view.rows() * cell++);
        const ui::PointF at = view.mapToWindow({rect.x + rect.width / 2, rect.y + rect.height / 2});
        FileOffer offer({url(path)}, kCopyOrMove | ui::AskAction);
        ui::Window& window = *desktop.window();
        *answer = ui::TestInput::dragEnter(window, at, &offer);
        ui::TestInput::dragMove(window, at);
        offer.picked = picked;
        return ui::TestInput::drop(window);
    };

    uint32_t answer = ui::NoAction;
    EXPECT_EQ(dropOn(same.filePath("a1"), ui::NoAction, &answer), uint32_t(ui::MoveAction));
    EXPECT_EQ(answer, ui::dropActions(kCopyOrMove, ui::MoveAction));
    EXPECT_TRUE(runUntil(loop, [&] { return exists(target.filePath("a1")) && !exists(same.filePath("a1")); }));

    EXPECT_EQ(dropOn(other.filePath("b1"), ui::NoAction, &answer), uint32_t(ui::CopyAction));
    EXPECT_EQ(answer, ui::dropActions(kCopyOrMove, ui::CopyAction));
    EXPECT_TRUE(runUntil(loop, [&] { return exists(target.filePath("b1")); }));
    EXPECT_TRUE(exists(other.filePath("b1")));

    EXPECT_EQ(dropOn(same.filePath("a2"), ui::CopyAction, &answer), uint32_t(ui::CopyAction));
    EXPECT_TRUE(runUntil(loop, [&] { return exists(target.filePath("a2")); }));
    EXPECT_TRUE(exists(same.filePath("a2")));

    EXPECT_EQ(dropOn(other.filePath("b2"), ui::MoveAction, &answer), uint32_t(ui::MoveAction));
    EXPECT_TRUE(runUntil(loop, [&] { return exists(target.filePath("b2")) && !exists(other.filePath("b2")); }));

    daemon.terminate();
    EXPECT_TRUE(daemon.waitForFinished(std::chrono::seconds(3)));
}

namespace {

const std::string gif("GIF89a\1\0\1\0\x80\0\0\0\0\0\xff\xff\xff,\0\0\0\0\1\0\1\0\0\2\2\x44\1\0;", 35);

class DeferredOffer final : public ui::DropOffer
{
public:
    explicit DeferredOffer(std::vector<std::string> types)
        : m_types(std::move(types))
    {
    }

    const std::vector<std::string>& mimeTypes() const override { return m_types; }
    uint32_t sourceActions() const override { return kCopyOrMove; }
    uint32_t action() const override { return ui::MoveAction; }

    void read(const std::string& type, std::function<void(std::string)> done) override
    {
        EXPECT_TRUE(hasMimeType(type));
        EXPECT_FALSE(deliverUrls || deliverImage);
        if (type == "text/uri-list" || type == "text/x-moz-url")
            deliverUrls = std::move(done);
        else
            deliverImage = std::move(done);
    }

    std::function<void(std::string)> deliverUrls;
    std::function<void(std::string)> deliverImage;

private:
    std::vector<std::string> m_types;
};

} // namespace

TEST(DropTest, DesktopPlacesDelayedImagesAtReleaseAndPreservesExistingFiles)
{
    TemporaryDir target;
    ASSERT_TRUE(fmtest::writeFile(target.filePath("Image.gif"), "existing"));
    WindowHost host;
    fm::DesktopWindow desktop(nullptr, host);
    auto& model = desktop.model();
    model.setUrl(url(target.path()));
    auto& window = *desktop.window();
    window.resize({1280, 800});
    window.show();
    auto& loop = s_app->loop();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready; }));
    window.grab();
    auto& view = *desktop.view();
    ASSERT_GT(view.columns(), 5);
    const auto center = [&](int cell) {
        const auto rect = view.cellRect(cell);
        return view.mapToWindow({rect.x + rect.width / 2, rect.y + rect.height / 2});
    };
    DeferredOffer text({"text/plain"});
    EXPECT_EQ(ui::TestInput::dragEnter(window, center(1), &text), ui::NoAction);
    ui::TestInput::dragLeave(window);

    for (int i = 1; i <= 2; ++i) {
        const int cell = view.rows() * (i + 1) + 1;
        DeferredOffer offer({i == 1 ? "image/gif" : "text/uri-list"});
        EXPECT_EQ(ui::TestInput::dragEnter(window, center(1), &offer), ui::CopyAction);
        EXPECT_EQ(ui::TestInput::dragMove(window, center(cell), ui::NoModifier), ui::CopyAction);
        EXPECT_EQ(ui::TestInput::drop(window), ui::CopyAction);
        if (i == 1) {
            ASSERT_TRUE(offer.deliverImage);
            offer.deliverImage(gif);
        } else {
            ASSERT_TRUE(offer.deliverUrls);
            offer.deliverUrls("data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAkQBADs=\r\n");
        }
        const auto path = target.filePath("Image (" + std::to_string(i) + ").gif");
        ASSERT_TRUE(runUntil(loop, [&] { return view.positioner().cellOfUrl(url(path)) >= 0; }));
        EXPECT_EQ(view.positioner().cellOfUrl(url(path)), cell);
        std::ifstream input(path);
        EXPECT_EQ(std::string(std::istreambuf_iterator<char>(input), {}), gif);
    }
    DeferredOffer both({"text/uri-list", "image/gif", "text/x-moz-url"});
    const int cell = view.rows() * 4;
    EXPECT_EQ(ui::TestInput::dragEnter(window, center(cell), &both), ui::CopyAction);
    EXPECT_FALSE(both.deliverImage || both.deliverUrls);
    EXPECT_EQ(ui::TestInput::drop(window), ui::CopyAction);
    ASSERT_TRUE(both.deliverImage);
    EXPECT_FALSE(both.deliverUrls);
    both.deliverImage(gif);
    const auto named = url(target.filePath("Image (3).gif"));
    ASSERT_TRUE(runUntil(loop, [&] { return view.positioner().cellOfUrl(named) == cell; }));
    DeferredOffer web({"text/x-moz-url", "text/html", "text/plain", "text/plain;charset=utf-8",
                       "application/octet-stream;name=\"photo.gif\""});
    const int webCell = view.rows() * 5;
    EXPECT_EQ(ui::TestInput::dragEnter(window, center(webCell), &web), ui::CopyAction);
    EXPECT_FALSE(web.deliverUrls || web.deliverImage);
    EXPECT_EQ(ui::TestInput::drop(window), ui::CopyAction);
    ASSERT_TRUE(web.deliverImage);
    web.deliverImage(gif);
    const auto photo = url(target.filePath("photo.gif"));
    ASSERT_TRUE(runUntil(loop, [&] { return view.positioner().cellOfUrl(photo) == webCell; }));
    EXPECT_EQ(std::filesystem::file_size(target.filePath("Image.gif")), 8u);
}

TEST(DropTest, DownloadsImageIntoFolderUnderPointer)
{
    TemporaryDir target;
    const auto folder = target.filePath("Photos");
    ASSERT_TRUE(std::filesystem::create_directory(folder));
    WindowHost host;
    fm::DesktopWindow desktop(nullptr, host);
    auto& model = desktop.model();
    model.setUrl(url(target.path()));
    auto& window = *desktop.window();
    window.resize({1280, 800});
    window.show();
    auto& loop = s_app->loop();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready; }));
    window.grab();
    auto& view = *desktop.view();
    const int cell = view.positioner().cellOfUrl(url(folder));
    ASSERT_GE(cell, 0);
    const auto rect = view.cellRect(cell);
    const auto at = view.mapToWindow({rect.x + rect.width / 2, rect.y + view.iconSize() / 2});

    const int server = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    ASSERT_GE(server, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    ASSERT_EQ(::bind(server, reinterpret_cast<sockaddr*>(&address), length), 0);
    ASSERT_EQ(::getsockname(server, reinterpret_cast<sockaddr*>(&address), &length), 0);
    ASSERT_EQ(::listen(server, 1), 0);

    const auto origin = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));
    FileOffer offer({origin + "/A%20photo.png?size=small#id"}, kCopyOrMove);
    EXPECT_EQ(ui::TestInput::dragEnter(window, at, &offer), ui::CopyAction);
    EXPECT_EQ(ui::TestInput::drop(window), ui::CopyAction);

    int client = -1;
    runUntil(loop, [&] { return (client = ::accept(server, nullptr, nullptr)) >= 0; });
    ::close(server);
    ASSERT_GE(client, 0);
    std::string request;
    ASSERT_TRUE(runUntil(loop, [&] {
        char buffer[2048];
        const auto count = ::recv(client, buffer, sizeof(buffer), MSG_DONTWAIT);
        if (count > 0)
            request.append(buffer, count);
        return request.find("\r\n\r\n") != std::string::npos;
    }));
    EXPECT_NE(request.find("User-Agent: CutefishFileManager/"), std::string::npos);
    const std::string response = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(gif.size()) + "\r\n\r\n" + gif;
    EXPECT_EQ(::send(client, response.data(), response.size(), MSG_NOSIGNAL), ssize_t(response.size()));
    ::close(client);
    ASSERT_TRUE(runUntil(loop, [&] { return exists(folder + "/A photo.gif"); }));
    EXPECT_EQ(std::filesystem::file_size(folder + "/A photo.gif"), gif.size());
}

TEST(DropTest, UrlOnlyOfferReadsUtf16AtRelease)
{
    TemporaryDir target;
    DeferredOffer offer({"text/x-moz-url"});
    ASSERT_TRUE(fm::Drop::accepts(offer));
    auto drop = fm::Drop::read(offer);
    EXPECT_FALSE(offer.deliverUrls);
    ASSERT_TRUE(drop->canSave(url(target.path())));
    drop->save(offer, url(target.path()), {});
    ASSERT_TRUE(offer.deliverUrls);
    const std::u16string source = u"data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAkQBADs=\nTitle";
    offer.deliverUrls(std::string(reinterpret_cast<const char*>(source.data()), source.size() * sizeof(char16_t)));
    ASSERT_TRUE(runUntil(s_app->loop(), [&] { return exists(target.filePath("Image.gif")); }));
}
