// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "core/preferences.h"
#include "core/standardfolders.h"
#include "model/foldermodel.h"
#include "views/columnbrowser.h"
#include "views/folderpage.h"
#include "views/listview.h"

#include "base/dbus.h"
#include "base/process.h"
#include "base/url.h"
#include "ui/application.h"
#include "ui/drag.h"
#include "ui/keys.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>

#include <unistd.h>

using namespace cutefish;
using fmtest::runUntil;

extern ui::Application* s_app;

static void collect(ui::View* view, const std::string& name, std::vector<ui::View*>& found)
{
    if (view->name() == name)
        found.push_back(view);
    for (const auto& child : view->children())
        collect(child.get(), name, found);
}

static std::vector<ui::View*> named(ui::View* view, const std::string& name)
{
    std::vector<ui::View*> found;
    collect(view, name, found);
    return found;
}

namespace {

// A folder "alpha", a folder "beta" and a file "gamma.txt" in one list.
class ColumnViewTest : public testing::Test
{
protected:
    void open(fm::FolderListView::Style style, double width)
    {
        ASSERT_TRUE(m_directory.isValid());
        std::filesystem::create_directory(m_directory.filePath("alpha"));
        std::filesystem::create_directory(m_directory.filePath("beta"));
        ASSERT_TRUE(fmtest::writeFile(m_directory.filePath("gamma.txt")));
        auto view = std::make_unique<fm::FolderListView>(m_model, style);
        m_view = view.get();
        m_window.resize({width, 400});
        m_window.setContentView(std::move(view));
        m_model.setUrl(base::url::fromLocalFile(m_directory.path()));
        ASSERT_TRUE(runUntil(s_app->loop(), [this] {
            return m_model.status() == fm::FolderModel::Status::Ready && m_model.count() == 3;
        }));
        m_window.show();
        m_window.grab();
    }

    int visibleChevrons()
    {
        int count = 0;
        for (ui::View* chevron : named(m_view, "folderChevron"))
            count += chevron->isVisible();
        return count;
    }

    fmtest::TemporaryDir m_directory;
    fm::FolderModel m_model;
    ui::Window m_window;
    fm::FolderListView* m_view = nullptr;
};

} // namespace

TEST_F(ColumnViewTest, ColumnShowsNamesAloneAndMarksFolders)
{
    // Wide enough for every column of the details.
    open(fm::FolderListView::Style::Column, 900);
    EXPECT_TRUE(named(m_view, "listHeader").empty());
    EXPECT_EQ(m_view->headerHeight(), m_view->topInset());
    const fm::ListColumns& columns = m_view->columns();
    EXPECT_FALSE(columns.showDate() || columns.showSize() || columns.showType());
    EXPECT_EQ(columns.nameWidth(), columns.availableWidth);
    EXPECT_EQ(visibleChevrons(), 2);
}

TEST_F(ColumnViewTest, DetailsKeepTheirHeaderAndColumns)
{
    open(fm::FolderListView::Style::Details, 900);
    EXPECT_EQ(named(m_view, "listHeader").size(), 1u);
    EXPECT_GT(m_view->headerHeight(), m_view->topInset());
    EXPECT_TRUE(m_view->columns().showType());
    EXPECT_EQ(visibleChevrons(), 0);
}

TEST_F(ColumnViewTest, PressSelectsTheRowUnderThePointer)
{
    open(fm::FolderListView::Style::Column, 220);
    for (int row = 0; row < m_model.count(); ++row) {
        const ui::RectF rect = m_view->rowRect(row);
        ui::TestInput::click(m_window, m_view->mapToWindow({rect.x + rect.width / 2, rect.y + rect.height / 2}));
        EXPECT_EQ(m_model.selectedRows(), std::vector<int> {row});
    }
    // The chevron stays inside its row.
    for (ui::View* chevron : named(m_view, "folderChevron")) {
        const ui::RectF rect = chevron->geometry();
        EXPECT_LE(rect.x + rect.width, m_view->columns().availableWidth);
    }
}

namespace {

class PageHost : public fm::FolderModelHost
{
public:
    void openFolders(const std::vector<std::string>&) override {}
    void showProperties(const fm::FileItemList&) override {}
    void showOpenWith(const std::string&) override {}
    void confirmDelete(const std::vector<std::string>&) override {}
    void confirmEmptyTrash() override {}
    void confirmLaunch(const std::string&) override {}
    void notify(const std::string&) override {}
};

// A page in the columns mode on top/alpha, beside top/beta, top/file.txt and
// sixty numbered files; alpha holds the folder inner, which holds deep.txt.
class ColumnBrowserTest : public testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(m_directory.isValid());
        m_top = m_directory.filePath("top");
        std::filesystem::create_directories(m_top + "/alpha/inner");
        std::filesystem::create_directories(m_top + "/beta");
        ASSERT_TRUE(fmtest::writeFile(m_top + "/alpha/inner/deep.txt"));
        ASSERT_TRUE(fmtest::writeFile(m_top + "/file.txt"));
        for (int i = 10; i < 70; ++i)
            ASSERT_TRUE(fmtest::writeFile(m_top + "/n" + std::to_string(i)));
        fm::Preferences::instance().setViewMethod(fm::Preferences::Columns);
        fm::FolderPage::Start start;
        start.url = base::url::fromLocalFile(m_top + "/alpha");
        auto page = std::make_unique<fm::FolderPage>(&m_host, start);
        m_page = page.get();
        m_window.resize({2000, 400});
        m_window.setContentView(std::move(page));
        m_window.show();
        ASSERT_TRUE(settle(m_top + "/alpha"));
        ASSERT_TRUE(until([this] { return column(m_top) && column(m_top)->model().selectedPath() == m_top + "/alpha"; }));
    }

    // The service that moves and copies files, for the test's time.
    bool startOperations()
    {
        base::EventLoop& loop = s_app->loop();
        fm::OperationsClient::instance();
        if (!m_operations.start(FILEMANAGER_DAEMON))
            return false;
        auto bus = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &loop);
        if (!bus)
            return false;
        const base::dbus::Proxy manager(bus.get(), "org.cutefish.FileOperations", "/org/cutefish/FileOperations",
                                        "org.cutefish.FileOperations.Manager1");
        m_operating = true;
        return runUntil(loop, [&] { return manager.call("CanUndo").value<bool>().has_value(); });
    }

    void TearDown() override
    {
        if (m_operating) {
            m_operations.terminate();
            EXPECT_TRUE(m_operations.waitForFinished(std::chrono::seconds(3)));
        }
        m_window.setContentView(std::make_unique<ui::View>());
        fm::Preferences::instance().setViewMethod(fm::Preferences::Grid);
    }

    bool until(const std::function<bool()>& condition)
    {
        return runUntil(s_app->loop(), [&] {
            m_window.grab();
            return condition();
        });
    }

    // Until the page shows the folder, listed.
    bool settle(const std::string& path)
    {
        return until([&] {
            return m_page->currentUrl() == path && m_page->model().status() == fm::FolderModel::Status::Ready;
        });
    }

    // The views on screen, from left to right.
    std::vector<fm::FolderListView*> views()
    {
        std::vector<fm::FolderListView*> found;
        for (ui::View* view : named(m_page, "FolderColumnView"))
            found.push_back(static_cast<fm::FolderListView*>(view));
        std::sort(found.begin(), found.end(), [](ui::View* a, ui::View* b) {
            return a->mapToWindow({}).x < b->mapToWindow({}).x;
        });
        return found;
    }

    std::vector<std::string> paths()
    {
        std::vector<std::string> result;
        for (fm::FolderListView* view : views())
            result.push_back(view->model().url());
        return result;
    }

    fm::FolderListView* column(const std::string& path)
    {
        for (fm::FolderListView* view : views()) {
            if (view->model().url() == path)
                return view;
        }
        return nullptr;
    }

    ui::PointF rowPoint(const std::string& path)
    {
        fm::FolderListView* view = column(fm::parentPath(path));
        const ui::RectF rect = view->rowRect(view->model().rowForUrl(base::url::fromLocalFile(path)));
        return view->mapToWindow({rect.x + 60, rect.y + rect.height / 2 - view->contentY()});
    }

    // Goes to top and selects an entry of it.
    void selectInTop(const std::string& name)
    {
        if (m_page->currentUrl() != m_top)
            m_page->openUrl(m_top);
        ASSERT_TRUE(settle(m_top));
        m_page->model().selectUrlsWhenListed({m_top + "/" + name});
        ASSERT_EQ(m_page->model().selectedPath(), m_top + "/" + name);
    }

    static int entries(const std::string& path)
    {
        return int(std::distance(std::filesystem::directory_iterator(path), std::filesystem::directory_iterator()));
    }

    bool press(uint32_t key, uint32_t modifiers = ui::NoModifier)
    {
        return m_page->view()->sendKey(ui::KeyEvent {.key = key, .modifiers = modifiers});
    }

    fmtest::TemporaryDir m_directory;
    std::string m_top;
    PageHost m_host;
    base::Process m_operations;
    bool m_operating = false;
    ui::Window m_window;
    fm::FolderPage* m_page = nullptr;
};

} // namespace

TEST(ColumnPathsTest, StartsAtTheNearestRoot)
{
    using Paths = std::vector<std::string>;
    EXPECT_EQ(fm::ColumnBrowser::columnPaths("/"), Paths {"/"});
    EXPECT_EQ(fm::ColumnBrowser::columnPaths("/usr/share"), (Paths {"/", "/usr", "/usr/share"}));
    const std::string home = fm::homePath();
    EXPECT_EQ(fm::ColumnBrowser::columnPaths(home), Paths {home});
    EXPECT_EQ(fm::ColumnBrowser::columnPaths(home + "/a/b"), (Paths {home, home + "/a", home + "/a/b"}));
    // A name that only starts alike is not inside the home folder.
    EXPECT_EQ(fm::ColumnBrowser::columnPaths(home + "x").front(), "/");
}

TEST_F(ColumnBrowserTest, ShowsTheFoldersOfThePath)
{
    EXPECT_EQ(paths(), fm::ColumnBrowser::columnPaths(m_top + "/alpha"));
    EXPECT_EQ(m_page->view(), column(m_top + "/alpha"));
    EXPECT_FALSE(m_page->view()->model().count() == 0);
    EXPECT_TRUE(column(m_top)->mutedSelection());
    const auto shown = views();
    for (size_t i = 1; i < shown.size(); ++i)
        EXPECT_EQ(shown[i]->mapToWindow({}).x - shown[i - 1]->mapToWindow({}).x, fm::ColumnBrowser::columnWidth);
}

TEST_F(ColumnBrowserTest, SelectedFolderShowsItsContents)
{
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return column(m_top + "/alpha/inner") != nullptr; }));
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha");
    EXPECT_TRUE(until([this] { return column(m_top + "/alpha/inner")->model().count() == 1; }));
    m_page->model().clearSelection();
    EXPECT_TRUE(until([this] { return column(m_top + "/alpha/inner") == nullptr; }));
}

TEST_F(ColumnBrowserTest, PressInAnotherColumnGoesToItsFolder)
{
    ui::TestInput::click(m_window, rowPoint(m_top + "/beta"));
    ASSERT_TRUE(settle(m_top));
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/beta");
    EXPECT_TRUE(until([this] { return paths().back() == m_top + "/beta"; }));
    // One column for each folder: the old one over the active is gone.
    std::vector<std::string> expected = fm::ColumnBrowser::columnPaths(m_top);
    expected.push_back(m_top + "/beta");
    EXPECT_EQ(paths(), expected);
    m_page->goBack();
    EXPECT_TRUE(settle(m_top + "/alpha"));
}

TEST_F(ColumnBrowserTest, PressInTheContentsGoesInside)
{
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] {
        fm::FolderListView* inner = column(m_top + "/alpha/inner");
        return inner && inner->model().count() == 1 && inner->model().status() == fm::FolderModel::Status::Ready;
    }));
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner/deep.txt"));
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/alpha/inner/deep.txt");
    EXPECT_TRUE(until([this] {
        return column(m_top + "/alpha")->model().selectedPath() == m_top + "/alpha/inner";
    }));
    EXPECT_EQ(paths(), fm::ColumnBrowser::columnPaths(m_top + "/alpha/inner"));
}

TEST_F(ColumnBrowserTest, ColumnsKeepTheirPlaceAsTheActiveOneChanges)
{
    fm::FolderListView* top = column(m_top);
    ASSERT_TRUE(until([top] { return top->maximumContentY() > 500; }));
    top->setContentY(500);
    m_window.grab();
    const int row = 30;
    const std::string path = top->model().item(row)->path;
    ui::TestInput::click(m_window, rowPoint(path));
    ASSERT_TRUE(settle(m_top));
    EXPECT_EQ(m_page->model().selectedPath(), path);
    EXPECT_EQ(m_page->view()->contentY(), 500);

    // And as it hands the folder on to a column beside it.
    m_page->openUrl(m_top + "/alpha");
    ASSERT_TRUE(settle(m_top + "/alpha"));
    ASSERT_TRUE(until([this] { return column(m_top)->model().selectedPath() == m_top + "/alpha"; }));
}

TEST_F(ColumnBrowserTest, ContextMenuWaitsForItsFolder)
{
    int menus = 0;
    m_page->onContextMenu = [&](ui::PointF) {
        ++menus;
        EXPECT_EQ(m_page->currentUrl(), m_top);
        EXPECT_EQ(m_page->model().selectedPath(), m_top + "/file.txt");
    };
    column(m_top)->revealIndex(column(m_top)->model().rowForUrl(base::url::fromLocalFile(m_top + "/file.txt")));
    m_window.grab();
    const ui::PointF point = rowPoint(m_top + "/file.txt");
    ui::TestInput::movePointer(m_window, point);
    ui::TestInput::press(m_window, point, ui::MouseButton::Right);
    ui::TestInput::release(m_window, point, ui::MouseButton::Right);
    EXPECT_TRUE(until([&] { return menus == 1; }));
    fmtest::runFor(s_app->loop(), 100);
    EXPECT_EQ(menus, 1);
}

TEST_F(ColumnBrowserTest, SearchResultsAndTrashShowTheList)
{
    m_page->model().setSearchHome(false);
    m_page->focusView();
    m_page->model().setSearchText("deep");
    EXPECT_EQ(m_page->view()->name(), "FolderListView");
    EXPECT_TRUE(views().empty());
    EXPECT_TRUE(m_page->view()->contentView()->hasFocus());
    EXPECT_TRUE(until([this] { return m_page->model().count() == 1; }));
    m_page->model().setSearchText({});
    EXPECT_EQ(m_page->view()->name(), "FolderColumnView");
    EXPECT_TRUE(until([this] { return paths() == fm::ColumnBrowser::columnPaths(m_top + "/alpha"); }));

    m_page->openUrl("trash:/");
    EXPECT_EQ(m_page->view()->name(), "FolderListView");
    m_page->goBack();
    EXPECT_EQ(m_page->view()->name(), "FolderColumnView");
    EXPECT_TRUE(settle(m_top + "/alpha"));
    // The choice itself stands.
    EXPECT_EQ(fm::Preferences::instance().viewMethod(), fm::Preferences::Columns);
}

// The search field keeps the keys as the view changes under it.
TEST_F(ColumnBrowserTest, SearchLeavesTheFocusElsewhere)
{
    class Field : public ui::View
    {
    public:
        bool acceptsFocus() const override { return true; }
    };
    auto* field = m_page->addChild<Field>();
    field->setFocus();
    ASSERT_TRUE(field->hasFocus());
    m_page->model().setSearchText("deep");
    EXPECT_TRUE(field->hasFocus());
    EXPECT_FALSE(m_page->view()->contentView()->hasFocus());
}

TEST_F(ColumnBrowserTest, HiddenFolderLeavesItsColumnUnmarkedUntilShown)
{
    std::filesystem::create_directories(m_top + "/.hidden");
    m_page->openUrl(m_top + "/.hidden");
    ASSERT_TRUE(settle(m_top + "/.hidden"));
    ASSERT_TRUE(column(m_top));
    EXPECT_TRUE(until([this] { return !column(m_top)->model().hasSelection(); }));
    m_page->model().setShowHiddenFiles(true);
    EXPECT_TRUE(until([this] { return column(m_top)->model().selectedPath() == m_top + "/.hidden"; }));
    m_page->model().setShowHiddenFiles(false);
}

TEST_F(ColumnBrowserTest, ContentsFollowARenameAndARemoval)
{
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return column(m_top + "/alpha/inner") != nullptr; }));
    std::filesystem::rename(m_top + "/alpha/inner", m_top + "/alpha/other");
    EXPECT_TRUE(until([this] { return column(m_top + "/alpha/other") != nullptr; }));
    EXPECT_EQ(column(m_top + "/alpha/inner"), nullptr);
    EXPECT_EQ(m_page->shownUrl(), m_top + "/alpha/other");
    std::filesystem::remove_all(m_top + "/alpha/other");
    EXPECT_TRUE(until([this] { return paths() == fm::ColumnBrowser::columnPaths(m_top + "/alpha"); }));
}

TEST_F(ColumnBrowserTest, UnreadableFolderDoesNotHoldTheColumns)
{
    if (::geteuid() == 0)
        GTEST_SKIP() << "root reads every folder";
    int messages = 0;
    const auto notified = m_page->model().notification.connect([&](const std::string&) { ++messages; });
    std::filesystem::permissions(m_top + "/alpha/inner", std::filesystem::perms::none);
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return column(m_top + "/alpha/inner") != nullptr; }));
    fmtest::runFor(s_app->loop(), 200);
    // Only going there says it cannot be read.
    EXPECT_EQ(messages, 0);
    m_page->openUrl(m_top + "/alpha/inner");
    EXPECT_TRUE(until([&] { return messages == 1; }));
    // The active column shows, not the one that stood in for it.
    EXPECT_TRUE(until([this] { return paths() == fm::ColumnBrowser::columnPaths(m_top + "/alpha/inner"); }));
    m_page->goBack();
    EXPECT_TRUE(settle(m_top + "/alpha"));
    std::filesystem::permissions(m_top + "/alpha/inner", std::filesystem::perms::owner_all);
}

TEST_F(ColumnBrowserTest, RemovedFolderIsReported)
{
    int removed = 0;
    const auto subscription = m_page->folderRemoved.connect([&] { ++removed; });
    std::filesystem::remove_all(m_top + "/alpha");
    EXPECT_TRUE(until([&] { return removed > 0; }));
    // As the window does.
    m_page->model().recoverFolder(m_top, m_top + "/alpha");
    // The path does not wait for the listing to leave it.
    EXPECT_EQ(m_page->shownUrl(), m_top);
    ASSERT_TRUE(settle(m_top));
    EXPECT_TRUE(until([this] { return paths() == fm::ColumnBrowser::columnPaths(m_top); }));
}

TEST_F(ColumnBrowserTest, NarrowPageShowsTheLastColumns)
{
    m_window.resize({460, 400});
    m_page->model().setUrl(m_top + "/alpha/inner");
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    m_window.grab();
    const double x = m_page->view()->mapToWindow({}).x;
    EXPECT_EQ(x + fm::ColumnBrowser::columnWidth, 460);
}

// A folder listed again as the active column changes is on screen throughout.
TEST_F(ColumnBrowserTest, NoColumnGoesBlankAsTheActiveOneChanges)
{
    // The first row's icon, against the empty bottom right of its column.
    const auto drawn = [this](double left) {
        const ui::Image frame = m_window.grab();
        const double scale = double(frame.width()) / 2000;
        const auto at = [&](double x, double y) { return frame.pixel(int((left + x) * scale), int(y * scale)); };
        const double y = m_page->view()->headerHeight() + 2 + fm::ListColumns::rowHeight() / 2;
        return !(at(6 + 10 + 11, y) == at(3, y));
    };
    const double top = column(m_top)->mapToWindow({}).x;
    const double alpha = column(m_top + "/alpha")->mapToWindow({}).x;
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return column(m_top + "/alpha/inner") != nullptr; }));

    int blank = 0;
    const auto watch = [&](const std::string& path) {
        return runUntil(s_app->loop(), [&] {
            blank += !drawn(top);
            blank += !drawn(alpha);
            return m_page->currentUrl() == path && m_page->model().status() == fm::FolderModel::Status::Ready;
        });
    };
    m_page->model().openSelected();
    EXPECT_TRUE(watch(m_top + "/alpha/inner"));
    EXPECT_EQ(blank, 0);
    // The click needs the row, which the column's own listing brings.
    ASSERT_TRUE(until([this] {
        const fm::FolderListView* alpha = column(m_top + "/alpha");
        return alpha && alpha->model().status() == fm::FolderModel::Status::Ready;
    }));
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    EXPECT_TRUE(watch(m_top + "/alpha"));
    EXPECT_EQ(blank, 0);
}

TEST_F(ColumnBrowserTest, ArrowKeysMoveBetweenColumns)
{
    const auto key = [this](uint32_t key) { return m_page->view()->sendKey(ui::KeyEvent {.key = key}); };
    // Down selects the first item, the folder inner.
    EXPECT_TRUE(key(ui::key::Down));
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/alpha/inner");
    EXPECT_TRUE(key(ui::key::Right));
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_TRUE(until([this] { return m_page->model().selectedPath() == m_top + "/alpha/inner/deep.txt"; }));
    // A file leads nowhere.
    EXPECT_TRUE(key(ui::key::Right));
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha/inner");

    EXPECT_TRUE(key(ui::key::Left));
    ASSERT_TRUE(settle(m_top + "/alpha"));
    EXPECT_TRUE(until([this] { return m_page->model().selectedPath() == m_top + "/alpha/inner"; }));
    EXPECT_TRUE(key(ui::key::Left));
    ASSERT_TRUE(settle(m_top));
    EXPECT_TRUE(until([this] { return m_page->model().selectedPath() == m_top + "/alpha"; }));
    // Up and Down go on from the folder come out of.
    const int row = m_page->model().selectedRows().front();
    EXPECT_TRUE(key(row == 0 ? ui::key::Down : ui::key::Up));
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/beta");
}

TEST_F(ColumnBrowserTest, RightStaysOutOfAnEmptyFolder)
{
    m_page->openUrl(m_top);
    ASSERT_TRUE(settle(m_top));
    m_page->model().selectUrlsWhenListed({m_top + "/beta"});
    ASSERT_TRUE(until([this] {
        fm::FolderListView* beta = column(m_top + "/beta");
        return beta && beta->model().status() == fm::FolderModel::Status::Ready;
    }));
    EXPECT_TRUE(m_page->view()->sendKey(ui::KeyEvent {.key = ui::key::Right}));
    EXPECT_EQ(m_page->currentUrl(), m_top);
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/beta");
}

TEST_F(ColumnBrowserTest, LeftStopsAtTheFirstColumn)
{
    m_page->openUrl("/");
    ASSERT_TRUE(settle("/"));
    EXPECT_TRUE(m_page->view()->sendKey(ui::KeyEvent {.key = ui::key::Left}));
    EXPECT_EQ(m_page->currentUrl(), "/");
}

// A drag out of another column does not make it the active one, and its
// column marks the folder of the path again.
TEST_F(ColumnBrowserTest, ColumnRecoversAfterADrag)
{
    fm::FolderModel& top = column(m_top)->model();
    top.clearSelection();
    top.setSelected(top.rowForUrl(base::url::fromLocalFile(m_top + "/file.txt")));
    top.setDragging(true);
    top.setDragging(false);
    EXPECT_EQ(top.selectedPath(), m_top + "/alpha");
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha");
    EXPECT_TRUE(m_page->view()->contentView()->hasFocus());
}

namespace {

class FilesOffer final : public ui::DropOffer
{
public:
    explicit FilesOffer(const std::string& path)
        : m_url(base::url::fromLocalFile(path))
    {
    }

    const std::vector<std::string>& mimeTypes() const override { return m_types; }
    uint32_t sourceActions() const override { return ui::CopyAction | ui::MoveAction; }
    uint32_t action() const override { return ui::MoveAction; }
    void read(const std::string&, std::function<void(std::string)> done) override { done(m_url + "\r\n"); }

private:
    std::string m_url;
    std::vector<std::string> m_types {"text/uri-list"};
};

} // namespace

TEST_F(ColumnBrowserTest, DropGoesIntoTheFolderUnderThePointer)
{
    ASSERT_TRUE(startOperations());

    ASSERT_TRUE(fmtest::writeFile(m_top + "/alpha/moved.txt"));
    // On a folder's row in another column, then on the active column's empty space.
    FilesOffer onRow(m_top + "/alpha/moved.txt");
    const ui::PointF beta = rowPoint(m_top + "/beta");
    ui::TestInput::dragEnter(m_window, beta, &onRow);
    ui::TestInput::dragMove(m_window, beta);
    ui::TestInput::drop(m_window);
    EXPECT_TRUE(until([this] { return std::filesystem::exists(m_top + "/beta/moved.txt"); }));
    EXPECT_FALSE(std::filesystem::exists(m_top + "/alpha/moved.txt"));

    FilesOffer onSpace(m_top + "/beta/moved.txt");
    fm::FolderListView* active = column(m_top + "/alpha");
    const ui::PointF space = active->mapToWindow({100, 350});
    ui::TestInput::dragEnter(m_window, space, &onSpace);
    ui::TestInput::dragMove(m_window, space);
    ui::TestInput::drop(m_window);
    EXPECT_TRUE(until([this] { return std::filesystem::exists(m_top + "/alpha/moved.txt"); }));
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha");
}

// The wheel scrolls the column under the pointer and leaves the others be.
TEST_F(ColumnBrowserTest, WheelScrollsOneColumn)
{
    m_window.resize({460, 400});
    ASSERT_TRUE(until([this] { return column(m_top)->maximumContentY() > 500; }));
    // The narrower window kept the active column in view.
    const double left = m_page->view()->mapToWindow({}).x;
    ASSERT_EQ(left + fm::ColumnBrowser::columnWidth, 460);
    ui::ScrollEvent event;
    event.value120Y = 120;
    event.deltaY = 15;
    for (double x : {left - 100, left + 100}) {
        ui::TestInput::scroll(m_window, {x, 200}, event);
        fmtest::runFor(s_app->loop(), 200);
        m_window.grab();
        EXPECT_EQ(m_page->view()->mapToWindow({}).x, left);
    }
    EXPECT_GT(column(m_top)->contentY(), 0);
}

TEST_F(ColumnBrowserTest, ShownFolderFollowsTheSelection)
{
    EXPECT_EQ(m_page->shownUrl(), m_top + "/alpha");
    std::vector<std::string> shown;
    const auto subscription = m_page->shownUrlChanged.connect([&] { shown.push_back(m_page->shownUrl()); });
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha/inner"; }));
    EXPECT_EQ(m_page->tabTitle(), "inner");
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha");

    // Into the folder and out again: it is the one shown all along.
    m_page->view()->sendKey(ui::KeyEvent {.key = ui::key::Right});
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    m_page->view()->sendKey(ui::KeyEvent {.key = ui::key::Left});
    ASSERT_TRUE(settle(m_top + "/alpha"));
    EXPECT_TRUE(until([this] { return column(m_top + "/alpha/inner") != nullptr; }));
    EXPECT_EQ(shown, std::vector<std::string> {m_top + "/alpha/inner"});

    // The current folder, from the path or the sidebar, shows alone again.
    m_page->openUrl(m_top + "/alpha");
    EXPECT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha"; }));
    EXPECT_EQ(column(m_top + "/alpha/inner"), nullptr);

    // A file has no folder of its own to show.
    m_page->openUrl(m_top);
    ASSERT_TRUE(settle(m_top));
    m_page->model().selectUrlsWhenListed({m_top + "/file.txt"});
    fmtest::runFor(s_app->loop(), 200);
    EXPECT_EQ(m_page->shownUrl(), m_top);
    // Nor do the other views.
    fm::Preferences::instance().setViewMethod(fm::Preferences::List);
    m_page->model().selectUrlsWhenListed({m_top + "/alpha"});
    fmtest::runFor(s_app->loop(), 200);
    EXPECT_EQ(m_page->shownUrl(), m_top);
}

TEST_F(ColumnBrowserTest, PasteGoesIntoTheShownFolder)
{
    ASSERT_TRUE(startOperations());
    selectInTop("file.txt");
    const int before = entries(m_top);
    press('c', ui::ControlModifier);
    selectInTop("beta");
    press('v', ui::ControlModifier);
    EXPECT_TRUE(until([this] { return std::filesystem::exists(m_top + "/beta/file.txt"); }));
    EXPECT_EQ(entries(m_top), before);
    EXPECT_EQ(m_page->currentUrl(), m_top);

    // A folder copied and pasted at once is duplicated beside itself.
    press('c', ui::ControlModifier);
    press('v', ui::ControlModifier);
    EXPECT_TRUE(until([&] { return entries(m_top) == before + 1; }));
    EXPECT_EQ(entries(m_top + "/beta"), 1);
}

TEST_F(ColumnBrowserTest, NewDocumentsGoIntoTheShownFolder)
{
    ASSERT_TRUE(startOperations());
    selectInTop("beta");
    const int before = entries(m_top);
    m_page->model().newFolder();
    ASSERT_TRUE(settle(m_top + "/beta"));
    // Named where it appears.
    EXPECT_TRUE(until([this] { return m_page->view()->isRenaming(); }));
    EXPECT_EQ(entries(m_top + "/beta"), 1);
    EXPECT_EQ(entries(m_top), before);
    m_page->view()->cancelRename();

    // Beside a selected file, and in the folder itself in the other views.
    selectInTop("file.txt");
    m_page->model().newTextFile();
    EXPECT_EQ(entries(m_top), before + 1);
    EXPECT_EQ(m_page->currentUrl(), m_top);
    fm::Preferences::instance().setViewMethod(fm::Preferences::List);
    selectInTop("beta");
    m_page->model().newTextFile();
    EXPECT_EQ(entries(m_top), before + 2);
    EXPECT_EQ(entries(m_top + "/beta"), 1);
}

TEST_F(ColumnBrowserTest, ReadOnlyFolderTakesNoNewDocuments)
{
    if (::geteuid() == 0)
        GTEST_SKIP() << "root writes to every folder";
    std::filesystem::permissions(m_top + "/beta", std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
    m_page->openUrl(m_top);
    ASSERT_TRUE(settle(m_top));
    selectInTop("beta");
    m_page->model().prepareContextMenu();
    EXPECT_FALSE(m_page->model().action("newFolder").enabled);
    m_page->model().newFolder();
    EXPECT_EQ(m_page->currentUrl(), m_top);
    std::filesystem::permissions(m_top + "/beta", std::filesystem::perms::owner_all);
}

TEST_F(ColumnBrowserTest, DividersStopBelowTheBars)
{
    m_page->setHeaderHeight(40);
    m_window.grab();
    const ui::Image frame = m_window.grab();
    const double scale = double(frame.width()) / 2000;
    const double edge = column(m_top)->mapToWindow({}).x + fm::ColumnBrowser::columnWidth;
    const auto divided = [&](double y) {
        const int row = int(y * scale);
        return !(frame.pixel(int((edge - 0.5) * scale), row) == frame.pixel(int((edge - 3) * scale), row));
    };
    EXPECT_FALSE(divided(1));
    EXPECT_FALSE(divided(20));
    EXPECT_FALSE(divided(38));
    EXPECT_TRUE(divided(42));
    EXPECT_TRUE(divided(395));
}

TEST_F(ColumnBrowserTest, SearchLooksInTheShownFolder)
{
    fm::FolderModel& model = m_page->model();
    model.setSearchHome(false);
    std::ofstream(m_top + "/needle-top.txt") << "x";
    std::ofstream(m_top + "/alpha/needle-in.txt") << "x";
    selectInTop("alpha");
    ASSERT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha"; }));
    std::vector<std::string> shown;
    const auto subscription = m_page->shownUrlChanged.connect([&] { shown.push_back(m_page->shownUrl()); });
    model.setSearchText("needle");
    EXPECT_EQ(model.searchFolder(), m_top + "/alpha");
    EXPECT_TRUE(until([&] { return model.status() == fm::FolderModel::Status::Ready && model.count() == 1; }));
    EXPECT_EQ(model.item(0)->name, "needle-in.txt");

    // Emptied and typed again at once, it is still in that folder.
    model.setSearchText({});
    model.setSearchText("needle-");
    EXPECT_EQ(model.searchFolder(), m_top + "/alpha");

    // Ended, the columns are as they were, under the same path all along.
    model.setSearchText({});
    EXPECT_TRUE(until([this] { return column(m_top + "/alpha") != nullptr; }));
    EXPECT_EQ(m_page->currentUrl(), m_top);
    EXPECT_EQ(model.selectedPath(), m_top + "/alpha");
    EXPECT_EQ(std::count(shown.begin(), shown.end(), m_top + "/alpha"), std::ptrdiff_t(shown.size()));

    // Back from a folder opened from the results, too.
    model.setSearchText("inner");
    ASSERT_TRUE(until([&] { return model.count() == 1; }));
    m_page->openUrl(m_top + "/alpha/inner");
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    m_page->goBack();
    ASSERT_TRUE(settle(m_top));
    EXPECT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha"; }));

    // With a file selected, in the folder that has it; so in the other views.
    selectInTop("file.txt");
    model.setSearchText("needle");
    EXPECT_EQ(model.searchFolder(), m_top);
    model.setSearchText({});
    fm::Preferences::instance().setViewMethod(fm::Preferences::List);
    selectInTop("alpha");
    model.setSearchText("needle");
    EXPECT_EQ(model.searchFolder(), m_top);
    model.setSearchText({});
}

TEST_F(ColumnBrowserTest, NewFolderIsNotTheRemovedOneRenamed)
{
    ui::TestInput::click(m_window, rowPoint(m_top + "/alpha/inner"));
    ASSERT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha/inner"; }));
    std::filesystem::remove_all(m_top + "/alpha/inner");
    std::filesystem::create_directory(m_top + "/alpha/fresh");
    EXPECT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha"; }));
    fmtest::runFor(s_app->loop(), 200);
    EXPECT_EQ(m_page->model().selectionCount(), 0);
}

TEST_F(ColumnBrowserTest, OtherViewsOpenTheShownFolder)
{
    auto& preferences = fm::Preferences::instance();
    for (const auto method : {fm::Preferences::List, fm::Preferences::Grid}) {
        preferences.setViewMethod(fm::Preferences::Columns);
        selectInTop("alpha");
        ASSERT_TRUE(until([this] { return m_page->shownUrl() == m_top + "/alpha"; }));
        preferences.setViewMethod(method);
        EXPECT_EQ(m_page->view()->name(), method == fm::Preferences::List ? "FolderListView" : "FolderGridView");
        EXPECT_TRUE(settle(m_top + "/alpha"));
        EXPECT_EQ(m_page->model().count(), 1);
        EXPECT_TRUE(m_page->view()->contentView()->hasFocus());
        // Back to where it was selected.
        m_page->goBack();
        EXPECT_TRUE(settle(m_top));
        EXPECT_EQ(m_page->model().selectedPath(), m_top + "/alpha");
    }

    // A selected file stays selected in its folder.
    preferences.setViewMethod(fm::Preferences::Columns);
    selectInTop("file.txt");
    fmtest::runFor(s_app->loop(), 200);
    preferences.setViewMethod(fm::Preferences::List);
    EXPECT_EQ(m_page->currentUrl(), m_top);
    EXPECT_EQ(m_page->model().selectedPath(), m_top + "/file.txt");

    // And there again: the folder is the one the columns are at.
    m_page->openUrl(m_top + "/alpha");
    ASSERT_TRUE(settle(m_top + "/alpha"));
    preferences.setViewMethod(fm::Preferences::Columns);
    EXPECT_EQ(m_page->currentUrl(), m_top + "/alpha");
    EXPECT_EQ(m_page->shownUrl(), m_top + "/alpha");
}

TEST_F(ColumnBrowserTest, ColumnsStartFromAPlace)
{
    using Paths = std::vector<std::string>;
    // Opened as a place in the sidebar is: nothing before it.
    m_page->openFrom(m_top, m_top);
    ASSERT_TRUE(settle(m_top));
    EXPECT_EQ(paths(), Paths {m_top});
    EXPECT_TRUE(press(ui::key::Left));
    EXPECT_EQ(m_page->currentUrl(), m_top);

    // It stays the start on the way in, and in another view and back.
    m_page->openUrl(m_top + "/alpha/inner");
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_TRUE(until([this] { return paths() == Paths {m_top, m_top + "/alpha", m_top + "/alpha/inner"}; }));
    fm::Preferences::instance().setViewMethod(fm::Preferences::List);
    fm::Preferences::instance().setViewMethod(fm::Preferences::Columns);
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_EQ(paths(), (Paths {m_top, m_top + "/alpha", m_top + "/alpha/inner"}));

    // The folder on show may be the place itself.
    m_page->openFrom(m_top + "/alpha/inner", m_top + "/alpha/inner");
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_EQ(paths(), Paths {m_top + "/alpha/inner"});
    // A typed path shows all the way there.
    m_page->openFrom({}, m_top + "/alpha/inner");
    ASSERT_TRUE(settle(m_top + "/alpha/inner"));
    EXPECT_EQ(paths(), fm::ColumnBrowser::columnPaths(m_top + "/alpha/inner"));

    // Left for a folder outside, the place counts no more.
    m_page->openFrom(m_top + "/alpha", m_top + "/alpha");
    ASSERT_TRUE(settle(m_top + "/alpha"));
    EXPECT_EQ(paths(), Paths {m_top + "/alpha"});
    m_page->openUrl(m_top + "/beta");
    ASSERT_TRUE(settle(m_top + "/beta"));
    EXPECT_EQ(m_page->columnsRoot(), "");
    EXPECT_EQ(paths(), fm::ColumnBrowser::columnPaths(m_top + "/beta"));

    // From Computer, the home folder does not become the start on the way.
    const std::string home = fm::homePath();
    EXPECT_EQ(fm::ColumnBrowser::columnPaths(home, "/").front(), "/");
    EXPECT_EQ(fm::ColumnBrowser::columnPaths(home, "/usr"), Paths {home});
}

// A press with a modifier on a selected item may start a drag of them all, so
// the columns follow what its release leaves selected.
TEST_F(ColumnBrowserTest, ModifierPressOnASelectedItemWaitsForTheRelease)
{
    using Rows = std::vector<std::string>;
    const std::string alpha = m_top + "/alpha";
    const std::string beta = m_top + "/beta";
    const std::string file = m_top + "/file.txt";
    const auto selected = [this] {
        Rows found;
        for (const std::string& url : m_page->model().selectedUrls())
            found.push_back(base::url::toLocalFile(url).value_or(url));
        std::sort(found.begin(), found.end());
        return found;
    };
    const auto shows = [this](const std::string& path) { return column(path) != nullptr; };

    // Added in a column that is not the active one: it becomes so with both.
    ui::TestInput::press(m_window, rowPoint(beta), ui::MouseButton::Left, ui::ControlModifier);
    ui::TestInput::release(m_window, rowPoint(beta));
    ASSERT_TRUE(settle(m_top));
    EXPECT_EQ(selected(), (Rows {alpha, beta}));
    EXPECT_TRUE(until([&] { return !shows(alpha) && !shows(beta); }));

    // Each press is on another row than the last, or it would be a double click.
    // Ctrl on one of them and moved away: the whole selection is dragged.
    ui::PointF point = rowPoint(alpha);
    ui::TestInput::press(m_window, point, ui::MouseButton::Left, ui::ControlModifier);
    EXPECT_EQ(selected(), (Rows {alpha, beta}));
    ui::TestInput::movePointer(m_window, {point.x + 40, point.y + 40});
    EXPECT_EQ(selected(), (Rows {alpha, beta}));
    ui::TestInput::release(m_window, {point.x + 40, point.y + 40});
    EXPECT_EQ(selected(), (Rows {alpha, beta}));

    // Released in place it goes, and the other's contents show.
    point = rowPoint(beta);
    ui::TestInput::press(m_window, point, ui::MouseButton::Left, ui::ControlModifier);
    EXPECT_EQ(selected(), (Rows {alpha, beta}));
    EXPECT_FALSE(shows(alpha));
    ui::TestInput::release(m_window, point);
    EXPECT_EQ(selected(), Rows {alpha});
    EXPECT_TRUE(until([&] { return shows(alpha) && !shows(beta); }));

    // Shift narrows the range on the release too.
    ui::TestInput::click(m_window, rowPoint(alpha));
    ASSERT_EQ(selected(), Rows {alpha});
    ui::TestInput::press(m_window, rowPoint(file), ui::MouseButton::Left, ui::ShiftModifier);
    ui::TestInput::release(m_window, rowPoint(file));
    ASSERT_EQ(selected(), (Rows {alpha, beta, file}));
    point = rowPoint(beta);
    ui::TestInput::press(m_window, point, ui::MouseButton::Left, ui::ShiftModifier);
    EXPECT_EQ(selected(), (Rows {alpha, beta, file}));
    ui::TestInput::release(m_window, point);
    EXPECT_EQ(selected(), (Rows {alpha, beta}));
}
