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
#include "ui/image.h"
#include "ui/theme.h"
#include "ui/menu.h"
#include "ui/test_input.h"
#include "ui/text_area.h"
#include "ui/window.h"

#include <gtest/gtest.h>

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

TEST(HeaderTest, DetailsPaneFollowsSelectionAndActiveTab)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    ASSERT_TRUE(fmtest::writeFile(directory.filePath("a.txt"), "First file"));
    ASSERT_TRUE(fmtest::writeFile(directory.filePath("b.txt"), "Second file"));
    auto& preferences = fm::Preferences::instance();
    struct RestorePreference {
        bool value;
        ~RestorePreference() { fm::Preferences::instance().setShowDetailsPane(value); }
    } restore {preferences.showDetailsPane()};
    preferences.setShowDetailsPane(false);
    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start, {600, 500});
    folderWindow.show();
    ui::Window& window = folderWindow.window();
    base::EventLoop& loop = s_app->loop();
    fm::FolderModel& first = folderWindow.currentPage()->model();
    ASSERT_TRUE(runUntil(loop, [&] { return first.status() == fm::FolderModel::Status::Ready && first.count() == 2; }));
    window.grab();

    auto* button = dynamic_cast<ui::HeaderButton*>(findView(window.contentView(), "detailsPaneButton"));
    auto* pane = findView(window.contentView(), "detailsPane");
    auto* pages = findView(window.contentView(), "pages");
    ASSERT_TRUE(button && pane && pages);
    auto* name = dynamic_cast<ui::Label*>(findView(pane, "detailsFileName"));
    auto* excerpt = dynamic_cast<ui::Label*>(findView(pane, "detailsExcerpt"));
    ASSERT_TRUE(name && excerpt);
    EXPECT_FALSE(pane->isVisible());
    const double originalWidth = pages->geometry().width;
    const auto center = button->mapToWindow({button->geometry().width / 2, button->geometry().height / 2});
    ui::TestInput::click(window, center);
    window.grab();
    EXPECT_TRUE(button->isChecked());
    EXPECT_TRUE(pane->isVisible());
    EXPECT_LT(pages->geometry().width, originalWidth);
    EXPECT_GE(pages->geometry().width, 240);
    EXPECT_TRUE(name->isVisible());
    EXPECT_EQ(name->text(), first.folderName());
    auto* empty = findView(pane, "detailsEmptyIcon");
    ASSERT_TRUE(empty);
    EXPECT_FALSE(empty->isVisible());

    first.setSelected(first.rowForUrl(base::url::fromLocalFile(directory.filePath("a.txt"))));
    EXPECT_EQ(name->text(), "a.txt");
    EXPECT_FALSE(empty->isVisible());
    ASSERT_TRUE(runUntil(loop, [&] { return excerpt->isVisible() && excerpt->text() == "First file"; }));
    // A normal click clears the previous selection; setSelected itself is additive.
    first.clearSelection();
    first.setSelected(first.rowForUrl(base::url::fromLocalFile(directory.filePath("b.txt"))));
    EXPECT_EQ(name->text(), "b.txt");
    EXPECT_FALSE(excerpt->isVisible());
    ASSERT_TRUE(runUntil(loop, [&] { return excerpt->isVisible() && excerpt->text() == "Second file"; }));
    first.selectAll();
    EXPECT_FALSE(name->isVisible());
    EXPECT_FALSE(excerpt->isVisible());
    first.clearSelection();
    first.setSelected(first.rowForUrl(base::url::fromLocalFile(directory.filePath("a.txt"))));

    folderWindow.openTab(start.url);
    EXPECT_TRUE(name->isVisible());
    EXPECT_EQ(name->text(), folderWindow.currentPage()->folderName());
    folderWindow.setCurrentTab(0);
    EXPECT_EQ(name->text(), "a.txt");
    first.clearSelection();
    EXPECT_TRUE(name->isVisible());
    EXPECT_EQ(name->text(), first.folderName());
    EXPECT_FALSE(excerpt->isVisible());
    preferences.setShowDetailsPane(false);
    window.grab();
    EXPECT_FALSE(button->isChecked());
    EXPECT_FALSE(pane->isVisible());
    EXPECT_DOUBLE_EQ(pages->geometry().width, originalWidth);
}

TEST(HeaderTest, DetailsPaneHeaderAndResize)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    auto& preferences = fm::Preferences::instance();
    struct RestorePreference {
        bool visible;
        double width;
        ~RestorePreference()
        {
            fm::Preferences::instance().setDetailsPaneWidth(width);
            fm::Preferences::instance().setShowDetailsPane(visible);
        }
    } restore {preferences.showDetailsPane(), preferences.detailsPaneWidth()};
    preferences.setShowDetailsPane(true);
    preferences.setDetailsPaneWidth(260);
    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start, {1050, 640});
    folderWindow.show();
    auto& window = folderWindow.window();
    auto* pane = findView(window.contentView(), "detailsPane");
    auto* header = findView(window.contentView(), "detailsHeaderBackdrop");
    auto* divider = findView(window.contentView(), "detailsDivider");
    auto* pages = findView(window.contentView(), "pages");
    ASSERT_TRUE(pane && header && divider && pages);
    window.setScale(1);
    const auto frame = window.grab();
    EXPECT_TRUE(header->isVisible());
    EXPECT_EQ(header->geometry().x, pane->geometry().x);
    EXPECT_EQ(header->geometry().width, pane->geometry().width);
    EXPECT_EQ(header->geometry().height, pane->geometry().y);
    // At the left of the right-hand header (away from the toolbar buttons):
    // an opaque page background, not the exposed translucent window surface.
    const auto sample = header->mapToWindow({10, 8});
    EXPECT_EQ(frame.pixel(int(sample.x), int(sample.y)), ui::Theme::current().secondBackground);
    EXPECT_DOUBLE_EQ(pane->geometry().width, 260);
    const auto edge = divider->mapToWindow({divider->geometry().width / 2, 100});
    dragBy(window, edge, {-60, 0});
    window.grab();
    EXPECT_DOUBLE_EQ(pane->geometry().width, 320);
    EXPECT_DOUBLE_EQ(preferences.detailsPaneWidth(), 320);
    window.resize({600, 500});
    window.grab();
    EXPECT_GE(pages->geometry().width, 240);
    EXPECT_GE(pane->geometry().width, 180);
    EXPECT_DOUBLE_EQ(preferences.detailsPaneWidth(), 320);
    window.resize({1050, 640});
    window.grab();
    EXPECT_DOUBLE_EQ(pane->geometry().width, 320);
    preferences.setShowDetailsPane(false);
    window.grab();
    EXPECT_FALSE(header->isVisible());
    EXPECT_FALSE(divider->isVisible());
}

TEST(HeaderTest, DetailsPaneImageMetadataAndResponsiveLayout)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    // A real image; the preview reports original dimensions, not thumbnail size.
    const auto pngPath = directory.filePath("picture.png");
    ui::Image picture(640, 360);
    for (int y = 0; y < picture.height(); ++y)
        for (int x = 0; x < picture.width(); ++x)
            picture.setPixel(x, y, ui::Color::rgb(0x3677A2));
    ASSERT_TRUE(picture.savePng(pngPath));
    const std::string longName = std::string(90, 'a') + ".txt";
    ASSERT_TRUE(fmtest::writeFile(directory.filePath(longName), "A line of text"));
    auto& preferences = fm::Preferences::instance();
    struct Restore {
        bool visible;
        double width;
        ~Restore()
        {
            fm::Preferences::instance().setDetailsPaneWidth(width);
            fm::Preferences::instance().setShowDetailsPane(visible);
        }
    } restore {preferences.showDetailsPane(), preferences.detailsPaneWidth()};
    preferences.setShowDetailsPane(true);
    preferences.setDetailsPaneWidth(310);
    WindowHost host;
    fm::FolderPage::Start start;
    start.url = base::url::fromLocalFile(directory.path());
    fm::FolderWindow folderWindow(&host, start, {1100, 640});
    folderWindow.show();
    auto& window = folderWindow.window();
    auto& model = folderWindow.currentPage()->model();
    auto& loop = s_app->loop();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && model.count() == 2; }));
    auto* pane = findView(window.contentView(), "detailsPane");
    ASSERT_TRUE(pane);
    auto* resolution = dynamic_cast<ui::Label*>(findView(pane, "detailsResolution"));
    auto* caption = findView(pane, "detailsFileSizeCaption");
    auto* value = findView(pane, "detailsFileSize");
    auto* section = findView(pane, "detailsSection");
    auto* name = dynamic_cast<ui::Label*>(findView(pane, "detailsFileName"));
    auto* preview = findView(pane, "detailsPreviewImage");
    ASSERT_TRUE(resolution && caption && value && section && name && preview);

    model.setSelected(model.rowForUrl(base::url::fromLocalFile(pngPath)));
    ASSERT_TRUE(runUntil(loop, [&] { return resolution->isVisible() && resolution->text() == "640 × 360"; }));
    ASSERT_TRUE(runUntil(loop, [&] { return preview->isVisible(); }));
    auto* badge = dynamic_cast<ui::Label*>(findView(pane, "detailsPreviewBadge"));
    ASSERT_TRUE(badge && badge->isVisible());
    EXPECT_EQ(badge->text(), "PNG");
    window.grab();
    EXPECT_TRUE(section->isVisible());
    EXPECT_EQ(name->text(), "picture.png");
    EXPECT_EQ(caption->geometry().y, value->geometry().y);
    EXPECT_LT(caption->geometry().x + caption->geometry().width, value->geometry().x);

    window.resize({600, 500});
    window.grab();
    EXPECT_EQ(caption->geometry().x, value->geometry().x);
    EXPECT_LT(caption->geometry().y, value->geometry().y);
    model.clearSelection();
    model.setSelected(model.rowForUrl(base::url::fromLocalFile(directory.filePath(longName))));
    ASSERT_TRUE(runUntil(loop, [&] { return !resolution->isVisible() && !preview->isVisible(); }));
    window.grab();
    EXPECT_EQ(name->text(), longName);
    EXPECT_LE(name->geometry().width, pane->geometry().width);
    model.clearSelection();
    EXPECT_TRUE(section->isVisible());
    EXPECT_TRUE(name->isVisible());
    EXPECT_EQ(name->text(), model.folderName());
    EXPECT_FALSE(resolution->isVisible());
    EXPECT_FALSE(preview->isVisible());
}

TEST(HeaderTest, DetailsPaneShowsCurrentFolderAndUpdatesListing)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto a = directory.filePath("Alpha");
    const auto b = directory.filePath("Beta");
    std::filesystem::create_directories(a);
    std::filesystem::create_directories(b);
    ASSERT_TRUE(fmtest::writeFile(a + "/note.txt", "Note"));
    ASSERT_TRUE(fmtest::writeFile(a + "/other.txt", "Other"));
    auto& preferences = fm::Preferences::instance();
    struct Restore {
        bool show;
        ~Restore() { fm::Preferences::instance().setShowDetailsPane(show); }
    } restore {preferences.showDetailsPane()};
    preferences.setShowDetailsPane(true);
    WindowHost host;
    fm::FolderWindow folderWindow(&host, {a, {}, {}, {}}, {1050, 640});
    folderWindow.show();
    auto& window = folderWindow.window();
    auto& loop = s_app->loop();
    auto* pane = findView(window.contentView(), "detailsPane");
    ASSERT_TRUE(pane);
    auto* name = dynamic_cast<ui::Label*>(findView(pane, "detailsFileName"));
    auto* type = dynamic_cast<ui::Label*>(findView(pane, "detailsFileType"));
    auto* count = dynamic_cast<ui::Label*>(findView(pane, "detailsFileSize"));
    auto* caption = dynamic_cast<ui::Label*>(findView(pane, "detailsFileSizeCaption"));
    auto* location = dynamic_cast<ui::Label*>(findView(pane, "detailsLocation"));
    auto* modified = dynamic_cast<ui::Label*>(findView(pane, "detailsModified"));
    auto* icon = findView(pane, "detailsFileIcon");
    auto* empty = findView(pane, "detailsEmptyIcon");
    auto* excerpt = findView(pane, "detailsExcerpt");
    ASSERT_TRUE(name && type && count && caption && location && modified && icon && empty && excerpt);
    auto& model = folderWindow.currentPage()->model();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && count->text() == "2"; }));
    EXPECT_EQ(name->text(), "Alpha");
    EXPECT_EQ(type->text(), "Folder");
    EXPECT_EQ(location->text(), a);
    EXPECT_FALSE(modified->text().empty());
    EXPECT_TRUE(icon->isVisible());
    EXPECT_FALSE(empty->isVisible());

    // A folder that becomes empty still has useful information.
    folderWindow.currentPage()->openUrl(b);
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && count->text() == "0"; }));
    EXPECT_EQ(name->text(), "Beta");
    EXPECT_EQ(location->text(), b);
    EXPECT_TRUE(icon->isVisible());
    ASSERT_TRUE(fmtest::writeFile(b + "/new.txt", "New"));
    model.refresh();
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready && count->text() == "1"; }));

    // The same panel returns to the folder after selecting a file.
    const int row = model.rowForUrl(base::url::fromLocalFile(b + "/new.txt"));
    ASSERT_GE(row, 0);
    model.setSelected(row);
    EXPECT_EQ(name->text(), "new.txt");
    ASSERT_TRUE(runUntil(loop, [&] { return excerpt->isVisible(); }));
    model.clearSelection();
    EXPECT_EQ(name->text(), "Beta");
    EXPECT_EQ(count->text(), "1");
    EXPECT_FALSE(excerpt->isVisible());
    EXPECT_EQ(location->text(), b);

    // A new tab shows its own current folder, not the other tab's metadata.
    folderWindow.openTab(a);
    auto& second = folderWindow.currentPage()->model();
    ASSERT_TRUE(runUntil(loop, [&] { return second.status() == fm::FolderModel::Status::Ready && count->text() == "2"; }));
    EXPECT_EQ(name->text(), "Alpha");
    EXPECT_EQ(location->text(), a);
    folderWindow.setCurrentTab(0);
    EXPECT_EQ(name->text(), "Beta");
    EXPECT_EQ(count->text(), "1");
    EXPECT_EQ(location->text(), b);

    // Search counts are explicitly results, never the folder's total.
    model.setSearchHome(false);
    model.setSearchText("new");
    ASSERT_TRUE(runUntil(loop, [&] { return !model.searchBusy() && model.status() == fm::FolderModel::Status::Ready
                                            && caption->text() == "Results" && count->text() == "1"; }));
    model.setSearchText({});
    ASSERT_TRUE(runUntil(loop, [&] { return model.status() == fm::FolderModel::Status::Ready
                                            && caption->text() == "Items" && count->text() == "1"; }));
}

TEST(HeaderTest, DetailsPanePreferencePersists)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const auto config = directory.filePath("filemanager.conf");
    {
        fm::Preferences preferences(config);
        EXPECT_FALSE(preferences.showDetailsPane());
        EXPECT_DOUBLE_EQ(preferences.detailsPaneWidth(), 310);
        preferences.setShowDetailsPane(true);
        preferences.setDetailsPaneWidth(330);
    }
    {
        fm::Preferences preferences(config);
        EXPECT_TRUE(preferences.showDetailsPane());
        EXPECT_DOUBLE_EQ(preferences.detailsPaneWidth(), 330);
        preferences.setShowDetailsPane(false);
    }
    fm::Preferences preferences(config);
    EXPECT_FALSE(preferences.showDetailsPane());
}
