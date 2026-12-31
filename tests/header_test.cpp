// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "core/preferences.h"
#include "model/foldermodel.h"
#include "views/folderpage.h"
#include "views/folderview.h"
#include "views/folderwindow.h"
#include "views/renameeditor.h"

#include "base/url.h"
#include "ui/application.h"
#include "ui/header_button.h"
#include "ui/label.h"
#include "ui/menu.h"
#include "ui/test_driver.h"
#include "ui/test_input.h"
#include "ui/text_area.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <memory>

using namespace cutefish;
using fmtest::runUntil;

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

} // namespace

static ui::View* findView(ui::View* view, const std::string& name)
{
    if (view->name() == name)
        return view;
    for (const auto& child : view->children()) {
        if (ui::View* found = findView(child.get(), name))
            return found;
    }
    return nullptr;
}

static void dragBy(ui::Window& window, ui::PointF from, ui::PointF delta)
{
    const ui::PointF to = {from.x + delta.x, from.y + delta.y};
    ui::TestInput::movePointer(window, from);
    ui::TestInput::press(window, from);
    ui::TestInput::movePointer(window, to);
    ui::TestInput::release(window, to);
}

TEST(HeaderTest, ViewModeButtonsSwitchAndFollowPreferences)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    auto& preferences = fm::Preferences::instance();
    preferences.setViewMethod(fm::Preferences::Grid);

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start, {600, 500});
    ui::Window& window = folderWindow.window();
    folderWindow.show();
    window.grab();

    auto* icons = dynamic_cast<ui::HeaderButton*>(findView(window.contentView(), "iconsButton"));
    auto* list = dynamic_cast<ui::HeaderButton*>(findView(window.contentView(), "listButton"));
    auto* search = findView(window.contentView(), "searchButton");
    auto* back = findView(window.contentView(), "backButton");
    ASSERT_TRUE(icons && list && search && back);
    const auto center = [](ui::View* view) {
        return view->mapToWindow({view->geometry().width / 2, view->geometry().height / 2});
    };
    for (double scale : {1.0, 1.75, 2.0}) {
        window.setScale(scale);
        window.grab();
        EXPECT_GT(icons->geometry().width, back->geometry().width);
        EXPECT_EQ(list->geometry().width, icons->geometry().width);
        EXPECT_EQ(icons->geometry().height, back->geometry().height);
        EXPECT_EQ(center(icons).y, center(back).y);
        EXPECT_EQ(center(list).y, center(search).y);
        EXPECT_EQ(center(list).x - center(icons).x, icons->geometry().width);
        auto* group = icons->parent();
        EXPECT_EQ(center(group).x, (center(icons).x + center(list).x) / 2);
        const double gap = search->mapToWindow({}).x - group->mapToWindow({group->geometry().width, 0}).x;
        EXPECT_DOUBLE_EQ(gap, 6);
    }

    EXPECT_TRUE(icons->isChecked());
    ui::TestInput::click(window, center(list));
    EXPECT_EQ(preferences.viewMethod(), fm::Preferences::List);
    EXPECT_EQ(folderWindow.currentPage()->view()->name(), "FolderListView");
    EXPECT_TRUE(list->isChecked());
    EXPECT_FALSE(icons->isChecked());

    ui::TestInput::click(window, center(icons));
    EXPECT_EQ(preferences.viewMethod(), fm::Preferences::Grid);
    EXPECT_EQ(folderWindow.currentPage()->view()->name(), "FolderGridView");
    EXPECT_TRUE(icons->isChecked());
    EXPECT_FALSE(list->isChecked());

    preferences.setViewMethod(fm::Preferences::List);
    EXPECT_TRUE(list->isChecked());
    EXPECT_FALSE(icons->isChecked());
    preferences.setViewMethod(fm::Preferences::Grid);
}

// A maximized window still moves from the path bar, as from the rest of the
// header; a click there still opens the editor.
TEST(HeaderTest, PathBarDragsMoveTheWindow)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::filesystem::create_directories(directory.filePath("a/b"));
    const std::string url = base::url::fromLocalFile(directory.filePath("a/b"));

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = url;
    fm::FolderWindow folderWindow(&host, start);
    ui::Window& window = folderWindow.window();
    folderWindow.show();
    fm::FolderModel& model = folderWindow.currentPage()->model();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready; }));
    window.setMaximized(true);
    window.grab();
    ASSERT_TRUE(window.states().maximized);

    ui::View* pathBar = findView(window.contentView(), "pathBar");
    ui::View* editor = findView(window.contentView(), "pathEditor");
    ASSERT_NE(pathBar, nullptr);
    ASSERT_NE(editor, nullptr);
    const double middle = pathBar->geometry().height / 2;
    const ui::PointF empty = pathBar->mapToWindow({pathBar->geometry().width - 10, middle});
    const ui::PointF crumb = pathBar->mapToWindow({20, middle});

    dragBy(window, empty, {0, 20});
    EXPECT_EQ(ui::TestInput::moveRequests(window), 1);
    window.grab();
    EXPECT_FALSE(editor->isVisible());

    dragBy(window, crumb, {30, 0});
    EXPECT_EQ(ui::TestInput::moveRequests(window), 2);
    fmtest::runFor(loop, 100);
    EXPECT_EQ(folderWindow.currentPage()->currentUrl(), directory.filePath("a/b"));

    ui::TestInput::click(window, empty);
    window.grab();
    EXPECT_TRUE(editor->isVisible());
    EXPECT_EQ(ui::TestInput::moveRequests(window), 2);
}

// A window can go in the turn its tabs changed: what the tab bar left for the
// next turn must not reach it.
TEST(HeaderTest, WindowGoesRightAfterItsTabsChange)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const std::string url = base::url::fromLocalFile(directory.path());

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = url;
    auto folderWindow = std::make_unique<fm::FolderWindow>(&host, start);
    folderWindow->show();
    fmtest::runFor(loop, 50);

    folderWindow->openTab(url);
    EXPECT_EQ(folderWindow->tabCount(), 2);
    folderWindow.reset();
    fmtest::runFor(loop, 50);
}

TEST(HeaderTest, WindowShowsItsMenusInTheMenuBar)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    auto folderWindow = std::make_unique<fm::FolderWindow>(&host, start);
    folderWindow->show();
    fmtest::runFor(loop, 50);

    ui::Menu* menu = folderWindow->window().mainMenu();
    ASSERT_TRUE(menu);
    const std::vector<ui::MenuRole> roles {ui::MenuRole::Application, ui::MenuRole::None, ui::MenuRole::None,
                                           ui::MenuRole::None, ui::MenuRole::None, ui::MenuRole::Windows};
    for (size_t i = 0; i < roles.size(); ++i) {
        ASSERT_TRUE(menu->submenu(i)) << i;
        EXPECT_EQ(menu->submenu(i)->role(), roles[i]) << i;
    }
    EXPECT_FALSE(menu->submenu(roles.size()));
    EXPECT_FALSE(findView(folderWindow->window().contentView(), "optionsButton"));

    // Opening a menu fills its rows from the folder's actions.
    ui::Menu* file = menu->submenu(1);
    ASSERT_TRUE(file->onAboutToShow);
    file->onAboutToShow();
    folderWindow.reset();
    fmtest::runFor(loop, 50);
}

// Sort By offers the direction beside the column, in icon view too, and the
// Trash keeps a direction of its own.
TEST(HeaderTest, SortByMenuChoosesTheDirection)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    for (const char* name : {"a.txt", "b.txt", "c.txt"})
        ASSERT_TRUE(fmtest::writeFile(directory.filePath(name)));
    auto& preferences = fm::Preferences::instance();
    preferences.setViewMethod(fm::Preferences::Grid);
    preferences.setSort(fm::Preferences::Name, false);
    const int trashMode = preferences.trashSortMode();
    const bool trashDesc = preferences.trashSortDesc();

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start);
    ui::Window& window = folderWindow.window();
    folderWindow.show();
    fm::FolderModel& model = folderWindow.currentPage()->model();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && model.count() == 3; }));
    EXPECT_EQ(model.item(0)->name, "a.txt");

    ui::TestDriver driver(window, [](const std::string& message) { ADD_FAILURE() << message; });
    const auto choose = [&](const std::string& item) {
        // View, and in it Sort By.
        ui::Menu* sort = window.mainMenu()->submenu(3)->submenu(3);
        ASSERT_TRUE(sort);
        sort->popup(&window, {100, 100});
        driver.choosePopupItem(item);
        fmtest::runFor(loop, 50);
    };

    choose("Descending");
    EXPECT_TRUE(preferences.sortDesc());
    EXPECT_EQ(preferences.sortMode(), fm::Preferences::Name);
    ASSERT_TRUE(runUntil(loop, [&] { return model.count() == 3 && model.item(0)->name == "c.txt"; }));

    // Another column keeps the direction.
    choose("Size");
    EXPECT_TRUE(preferences.sortDesc());
    EXPECT_EQ(preferences.sortMode(), fm::Preferences::Size);
    choose("Name");
    choose("Ascending");
    EXPECT_FALSE(preferences.sortDesc());
    ASSERT_TRUE(runUntil(loop, [&] { return model.count() == 3 && model.item(0)->name == "a.txt"; }));
    EXPECT_EQ(preferences.trashSortDesc(), trashDesc);

    folderWindow.currentPage()->openUrl("trash:/");
    ASSERT_TRUE(model.isTrash());
    choose(trashDesc ? "Ascending" : "Descending");
    EXPECT_EQ(preferences.trashSortDesc(), !trashDesc);
    EXPECT_EQ(preferences.trashSortMode(), trashMode);
    EXPECT_FALSE(preferences.sortDesc());
    preferences.setTrashSort(trashMode, trashDesc);
}

// The side buttons go through the folder history wherever the pointer is, and
// act on nothing under it.
TEST(HeaderTest, SideButtonsGoBackAndForward)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::filesystem::create_directories(directory.filePath("a/b"));
    const std::string root = directory.path();
    const std::string a = directory.filePath("a");
    auto& preferences = fm::Preferences::instance();

    for (const int method : {fm::Preferences::Grid, fm::Preferences::List}) {
        SCOPED_TRACE(method);
        preferences.setViewMethod(method);
        WindowHost host;
        fm::FolderPage::Start start;
        start.url = base::url::fromLocalFile(root);
        fm::FolderWindow folderWindow(&host, start);
        ui::Window& window = folderWindow.window();
        folderWindow.show();
        fm::FolderPage* page = folderWindow.currentPage();
        fm::FolderModel& model = page->model();
        const auto listed = [&](const std::string& path) {
            const bool ready = runUntil(loop, [&] {
                return page->currentUrl() == path && model.status() == fm::FolderModel::Status::Ready
                        && model.count() == 1;
            });
            window.grab();
            return ready;
        };
        ASSERT_TRUE(listed(root));
        page->openUrl(a);
        ASSERT_TRUE(listed(a));

        fm::FolderView* view = page->view();
        const bool grid = method == fm::Preferences::Grid;
        const ui::PointF onItem = view->mapToWindow({70, view->headerHeight() + (grid ? 50 : 20)});
        const ui::PointF empty = view->mapToWindow({view->geometry().width / 2, view->geometry().height - 40});
        ui::View* pathBar = findView(window.contentView(), "pathBar");
        ASSERT_NE(pathBar, nullptr);
        const ui::PointF header = pathBar->mapToWindow({20, pathBar->geometry().height / 2});

        ui::TestInput::click(window, onItem);
        ASSERT_TRUE(model.isSelected(0));

        for (const ui::PointF point : {onItem, empty, header}) {
            SCOPED_TRACE(::testing::Message() << point.x << ", " << point.y);
            model.clearSelection();
            ui::TestInput::click(window, point, ui::MouseButton::Back);
            ASSERT_TRUE(listed(root));
            // Nowhere further back.
            ui::TestInput::click(window, point, ui::MouseButton::Back);
            ASSERT_TRUE(listed(root));
            model.clearSelection();
            ui::TestInput::click(window, point, ui::MouseButton::Forward);
            ASSERT_TRUE(listed(a));
            EXPECT_FALSE(model.hasSelection());
            ui::TestInput::click(window, point, ui::MouseButton::Forward);
            ASSERT_TRUE(listed(a));
            EXPECT_FALSE(model.hasSelection());
        }

        // The selection stays where a side button has nowhere to go.
        model.setSelected(0);
        ui::TestInput::click(window, empty, ui::MouseButton::Forward);
        EXPECT_TRUE(model.hasSelection());
    }
    preferences.setViewMethod(fm::Preferences::Grid);
}

// Nor do they press the crumb of the folded folders or a search's clear button.
TEST(HeaderTest, SideButtonsLeaveThePathBarAlone)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const std::string root = directory.path();
    std::string deep = root;
    for (int i = 0; i < 8; ++i)
        deep += "/a folder with a long name " + std::to_string(i);
    std::filesystem::create_directories(deep);

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(root);
    fm::FolderWindow folderWindow(&host, start);
    ui::Window& window = folderWindow.window();
    folderWindow.show();
    fm::FolderPage* page = folderWindow.currentPage();
    fm::FolderModel& model = page->model();
    const auto listed = [&](const std::string& path) {
        const bool ready = runUntil(loop, [&] {
            return page->currentUrl() == path && model.status() == fm::FolderModel::Status::Ready;
        });
        window.grab();
        return ready;
    };
    const auto menuOpen = [&] {
        const auto& windows = s_app->windows();
        return std::any_of(windows.begin(), windows.end(), [&](const ui::Window* popup) {
            return popup->isPopup() && popup->parentWindow() == &window && !popup->isHidden();
        });
    };
    ASSERT_TRUE(listed(root));
    page->openUrl(deep);
    ASSERT_TRUE(listed(deep));

    ui::View* pathBar = findView(window.contentView(), "pathBar");
    ASSERT_NE(pathBar, nullptr);
    ui::View* crumbs = findView(pathBar, "breadcrumbs");
    ASSERT_NE(crumbs, nullptr);
    ui::Label* fold = nullptr;
    for (const auto& child : crumbs->children()) {
        if (auto* label = dynamic_cast<ui::Label*>(child.get()); label && label->text() == "…")
            fold = label;
    }
    ASSERT_NE(fold, nullptr);
    ASSERT_TRUE(fold->isVisible());
    const ui::PointF onFold = fold->mapToWindow({fold->geometry().width / 2, fold->geometry().height / 2});

    ui::TestInput::click(window, onFold, ui::MouseButton::Forward);
    EXPECT_FALSE(menuOpen());
    EXPECT_EQ(page->currentUrl(), deep);
    ui::TestInput::click(window, onFold, ui::MouseButton::Back);
    EXPECT_FALSE(menuOpen());
    ASSERT_TRUE(listed(root));
    ui::TestInput::click(window, onFold, ui::MouseButton::Forward);
    EXPECT_FALSE(menuOpen());
    ASSERT_TRUE(listed(deep));

    model.setSearchText("nothing");
    window.grab();
    ui::View* editor = findView(pathBar, "pathEditor");
    ASSERT_NE(editor, nullptr);
    ASSERT_TRUE(editor->isVisible());
    const ui::RectF bar = pathBar->geometry();
    const ui::PointF onClear = pathBar->mapToWindow({bar.width - 14, bar.height / 2});

    ui::TestInput::click(window, onClear, ui::MouseButton::Forward);
    EXPECT_EQ(model.searchText(), "nothing");
    ui::TestInput::click(window, onClear);
    EXPECT_EQ(model.searchText(), "");
    window.grab();

    model.setSearchText("nothing");
    window.grab();
    ui::TestInput::click(window, onClear, ui::MouseButton::Back);
    EXPECT_EQ(model.searchText(), "");
    EXPECT_EQ(page->currentUrl(), deep);
    ASSERT_TRUE(listed(deep));

    // The left button does open the folded folders.
    ui::TestInput::click(window, onFold);
    EXPECT_TRUE(menuOpen());
}

// A new session language takes the text again where the user was: the tabs,
// the folder and its history, the selection and an open rename with its text.
TEST(HeaderTest, LanguageChangeKeepsWhereTheUserWas)
{
    base::EventLoop& loop = s_app->loop();
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    std::filesystem::create_directories(directory.filePath("a"));
    ASSERT_TRUE(fmtest::writeFile(directory.filePath("a/notes.txt")));
    ASSERT_TRUE(fmtest::writeFile(directory.filePath("a/other.txt")));
    const std::string other = base::url::fromLocalFile(directory.filePath("a/other.txt"));

    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start);
    ui::Window& window = folderWindow.window();
    folderWindow.show();
    folderWindow.openTab(start.url);
    folderWindow.setCurrentTab(0);
    fm::FolderPage* page = folderWindow.currentPage();
    fm::FolderModel& model = page->model();
    page->openUrl(directory.filePath("a"));
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && model.count() == 2; }));
    window.grab();
    const int row = model.rowForUrl(other);
    ASSERT_GE(row, 0);
    fm::FolderView* view = page->view();
    view->setCurrentIndex(row);
    model.setSelected(row);
    window.grab();
    view->rename();
    ASSERT_TRUE(view->isRenaming());
    auto* editor = static_cast<fm::RenameEditor*>(findView(view, "renameEditor"));
    ASSERT_NE(editor, nullptr);
    auto* field = static_cast<ui::TextArea*>(editor->children().front().get());
    field->setText("draft.txt");

    ui::Application::instance()->languageChanged.emit();
    fmtest::runFor(loop, 100);
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready; }));
    window.grab();

    EXPECT_EQ(folderWindow.tabCount(), 2);
    EXPECT_EQ(folderWindow.currentTab(), 0);
    EXPECT_EQ(folderWindow.currentPage(), page);
    EXPECT_EQ(page->currentUrl(), directory.filePath("a"));
    EXPECT_TRUE(model.canGoBack());
    EXPECT_EQ(model.count(), 2);
    EXPECT_EQ(model.selectedUrls(), std::vector<std::string> {other});
    EXPECT_EQ(page->view(), view);
    EXPECT_TRUE(view->isRenaming());
    EXPECT_EQ(findView(view, "renameEditor"), editor);
    EXPECT_EQ(field->text(), "draft.txt");
}
