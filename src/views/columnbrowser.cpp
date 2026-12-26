// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "views/columnbrowser.h"
#include "core/mounts.h"
#include "core/preferences.h"
#include "core/standardfolders.h"
#include "model/foldermodel.h"
#include "views/listview.h"

#include "base/event_loop.h"
#include "base/url.h"
#include "ui/color_provider.h"
#include "ui/header_backdrop.h"
#include "ui/image_view.h"
#include "ui/painter.h"
#include "ui/theme.h"
#include "ui/window.h"

#include <algorithm>
#include <utility>

namespace fm {

static constexpr double kDivider = 1;

static bool isInside(const std::string& path, const std::string& folder)
{
    return path != folder && path.starts_with(folder.ends_with('/') ? folder : folder + '/');
}

// One folder's column: its view, the blur under the window's bars and the
// divider at its right.
class ColumnBrowser::Column : public ui::View
{
public:
    // Over the page's model.
    explicit Column(FolderModel& model)
        : m_model(&model)
    {
        create();
        setName("activeColumn");
    }

    // With a model of its own.
    Column(FolderModelHost* host, const std::string& path)
        : m_path(path)
        , m_ownModel(std::make_unique<FolderModel>(host))
        , m_model(m_ownModel.get())
    {
        create();
        setName("column");
        m_view->setMutedSelection(true);
        const auto applySort = [this] {
            const Preferences& preferences = Preferences::instance();
            m_model->setSortMode(preferences.sortMode());
            m_model->setSortDesc(preferences.sortDesc());
        };
        applySort();
        subscriptions.push_back(Preferences::instance().changed.connect(applySort));
        subscriptions.push_back(m_model->listingCompleted.connect([this] {
            removePicture();
            if (!m_next.empty() && !m_model->hasSelection())
                m_model->selectUrlsWhenListed({m_next});
        }));
        m_model->setUrl(base::url::fromLocalFile(path));
    }

    const std::string& path() const { return m_path; }
    FolderModel& model() const { return *m_model; }
    FolderListView* view() const { return m_view; }

    void setInsets(double top, double bottom)
    {
        m_view->setTopInset(top);
        m_view->setBottomInset(bottom);
        requestLayout();
        requestPaint();
    }

    void setDivided(bool divided)
    {
        m_divided = divided;
        requestLayout();
        requestPaint();
    }

    // Selects the folder the next column shows, by its path. One that is not
    // listed, such as a hidden one, leaves nothing selected until it is.
    void select(const std::string& path)
    {
        m_next = base::url::fromLocalFile(path);
        if (m_model->selectedUrls() == std::vector<std::string> {m_next})
            return;
        m_model->clearSelection();
        m_model->selectUrlsWhenListed({m_next});
    }

    // Shows the picture until the folder is listed, then the rows at the offset.
    void setPicture(const ui::Bitmap& picture, double contentY)
    {
        if (picture.isNull() || m_model->status() == FolderModel::Status::Ready)
            return;
        const ui::Bitmap image = picture.converted(ui::Bitmap::Format::Argb32Premultiplied);
        m_picture = addChild<ui::ImageView>();
        m_picture->setPixels(image.width(), image.height(), reinterpret_cast<const uint32_t*>(image.bits()),
                             image.stride(), true, 1);
        m_contentY = contentY;
        requestLayout();
    }

    std::vector<base::Subscription> subscriptions;

protected:
    void layout() override
    {
        const double width = std::max(0.0, geometry().width - (m_divided ? kDivider : 0));
        m_view->setGeometry({0, 0, width, geometry().height});
        m_backdrop->setBaseColor(ui::Theme::current().secondBackground);
        m_backdrop->setVisible(m_view->topInset() > 0);
        m_backdrop->setGeometry({0, 0, geometry().width, m_view->headerHeight()});
        if (m_picture)
            m_picture->setGeometry(localRect());
    }

    void paint(ui::Painter& painter) override
    {
        painter.fillRect(localRect(), ui::Theme::current().secondBackground);
        // Below the window's bars, which are clear over an unscrolled column.
        const double top = m_view->headerHeight();
        if (m_divided)
            painter.drawRoundedRect({geometry().width - kDivider, top, kDivider, geometry().height - top}, {},
                                    ui::color(ui::ColorId::HeaderSeparator));
    }

private:
    void create()
    {
        setClipsChildren(true);
        m_view = addChild<FolderListView>(*m_model, FolderListView::Style::Column);
        m_view->setBottomCornerRadius(ui::Theme::current().windowRadius);
        // Over the divider's strip too, so the bars look the same all along.
        m_backdrop = addChild<ui::HeaderBackdrop>(m_view);
    }

    void removePicture()
    {
        if (!m_picture)
            return;
        std::shared_ptr<View> gone = takeChild(std::exchange(m_picture, nullptr));
        base::EventLoop::current()->post([gone] {});
        m_view->forceLayout();
        m_view->setContentY(m_contentY);
    }

    std::string m_path;
    std::string m_next;
    std::unique_ptr<FolderModel> m_ownModel;
    FolderModel* m_model;
    FolderListView* m_view = nullptr;
    ui::HeaderBackdrop* m_backdrop = nullptr;
    ui::ImageView* m_picture = nullptr;
    double m_contentY = 0;
    bool m_divided = true;
};

// The columns side by side, as high as the browser.
class ColumnBrowser::Strip : public ui::View
{
public:
    explicit Strip(ColumnBrowser* browser)
        : m_browser(browser)
    {
    }

    ui::SizeF sizeHint() const override
    {
        const double viewport = m_browser->geometry().width;
        return {m_browser->m_alone ? viewport : std::max(viewport, count * columnWidth), 0};
    }

    // Each column's place, the cover sharing the active one's.
    std::vector<std::pair<Column*, int>> places;
    int count = 1;

protected:
    void layout() override
    {
        for (const auto& [column, place] : places) {
            const double width = m_browser->m_alone ? geometry().width : columnWidth;
            column->setGeometry({place * columnWidth, 0, width, geometry().height});
        }
    }

private:
    ColumnBrowser* m_browser;
};

ColumnBrowser::ColumnBrowser(FolderModelHost* host, FolderModel& model, const std::string& root)
    : m_host(host)
    , m_model(model)
    , m_root(root)
{
    setName("columnBrowser");
    setScrollDirections(true, false);
    setBottomCornerRadius(ui::Theme::current().windowRadius);
    m_strip = setContent<Strip>(this);
    m_active = m_strip->addChild<Column>(model);

    m_childTimer.setSingleShot(true);
    m_childTimer.setInterval(std::chrono::milliseconds(100));
    m_childTimer.onTimeout = [this] { updateChild(); };

    m_subscriptions.push_back(model.aboutToLeaveFolder.connect([this] {
        m_left = {};
        if (m_alone || !window() || m_active->geometry().width <= 0)
            return;
        m_left = {m_model.url(), m_active->view()->contentY(), m_active->grab(std::max(1.0, window()->scale()))};
    }));
    m_subscriptions.push_back(model.urlChanged.connect([this] {
        m_pendingMenu.reset();
        m_selectFirst = false;
        rebuild();
    }));
    m_subscriptions.push_back(model.searchChanged.connect([this] { rebuild(); }));
    m_subscriptions.push_back(model.selectionChanged.connect([this] { m_childTimer.start(); }));
    m_subscriptions.push_back(model.listingCompleted.connect([this] { listed(); }));
    m_subscriptions.push_back(model.statusChanged.connect([this] {
        if (m_model.status() == FolderModel::Status::Canceled)
            listed();
    }));
    // A volume listed after its folder was opened is where the columns start.
    m_subscriptions.push_back(MountsClient::instance().mountsChanged.connect([this] {
        if (m_alone || columnPaths(m_model.url(), m_root).size() == m_ancestors.size() + 1)
            return;
        rebuild();
        m_childTimer.start();
    }));
    // Back from a search, the folder it was in is selected again once listed.
    m_shown = model.searchFolder();
    rebuild();
    m_childTimer.start();
}

ColumnBrowser::~ColumnBrowser()
{
    *m_alive = false;
}

FolderListView* ColumnBrowser::activeView() const
{
    return m_active->view();
}

void ColumnBrowser::setInsets(double top, double bottom)
{
    if (top == m_topInset && bottom == m_bottomInset)
        return;
    m_topInset = top;
    m_bottomInset = bottom;
    for (const auto& [column, place] : m_strip->places)
        column->setInsets(top, bottom);
}

std::vector<std::string> ColumnBrowser::columnPaths(const std::string& path, const std::string& start)
{
    const std::string folder = cleanPath(path);
    const auto within = [&folder](const std::string& root) {
        return folder == root || folder.starts_with(root == "/" ? root : root + '/');
    };
    std::string root = "/";
    if (const std::string mount = MountsClient::instance().mountAt(folder).path; !mount.empty())
        root = cleanPath(mount);
    if (const std::string home = homePath(); home.size() > root.size() && within(home))
        root = home;
    if (!start.empty() && within(cleanPath(start)))
        root = cleanPath(start);

    std::vector<std::string> paths {folder};
    while (paths.back() != root && paths.back() != "/")
        paths.push_back(parentPath(paths.back()));
    std::reverse(paths.begin(), paths.end());
    return paths;
}

ColumnBrowser::Column* ColumnBrowser::makeColumn(const std::string& path)
{
    Column* column = m_strip->addChild<Column>(m_host, path);
    column->setInsets(m_topInset, m_bottomInset);
    if (path == m_left.path)
        column->setPicture(m_left.image, m_left.contentY);

    FolderListView* view = column->view();
    // The release, not the press, which may start a drag out of the column.
    view->onReleased = [this, column] { activate(column->path(), column->model().selectedUrls()); };
    view->onActivated = [this, column](int row) {
        const FileItemPtr item = column->model().item(row);
        if (item && item->isDir && item->isLocalFile())
            activate(item->path, {});
        else
            column->model().openSelected();
    };
    view->onContextMenu = [this, column](ui::PointF position) {
        activate(column->path(), column->model().selectedUrls(), position);
    };
    // A drag leaves the column inactive: what it selected to drag goes.
    column->subscriptions.push_back(column->model().draggingChanged.connect([this, column] {
        if (column->model().dragging())
            return;
        const auto next = std::find(m_ancestors.begin(), m_ancestors.end(), column);
        if (next == m_ancestors.end())
            column->model().clearSelection();
        else
            column->select(next + 1 == m_ancestors.end() ? m_model.url() : (*(next + 1))->path());
        if (m_active->view()->contentView())
            m_active->view()->contentView()->setFocus();
    }));
    return column;
}

// Later: its own press or listing may be what ends it.
void ColumnBrowser::discard(Column* column)
{
    if (!column)
        return;
    std::erase_if(m_strip->places, [column](const auto& place) { return place.first == column; });
    std::shared_ptr<View> gone = m_strip->takeChild(column);
    base::EventLoop::current()->post([gone] {});
}

void ColumnBrowser::activate(const std::string& path, const std::vector<std::string>& selection,
                             std::optional<ui::PointF> menu)
{
    // Not from inside the column's own event, as the columns change.
    base::EventLoop::current()->post([this, alive = m_alive, path, selection, menu] {
        if (!*alive || !onActivated)
            return;
        onActivated(path, selection);
        if (!*alive || !menu)
            return;
        m_pendingMenu = menu;
        if (m_model.status() == FolderModel::Status::Ready)
            listed();
    });
}

void ColumnBrowser::rebuild()
{
    const std::string url = m_model.url();
    m_alone = !url.starts_with('/') || !m_model.searchText().empty() || m_model.opensFoldersInWindows();

    std::vector<Column*> old = std::exchange(m_ancestors, {});
    for (Column* column : {std::exchange(m_child, nullptr), std::exchange(m_cover, nullptr)}) {
        if (column)
            old.push_back(column);
    }
    const auto take = [&old](const std::string& path) -> Column* {
        const auto found = std::find_if(old.begin(), old.end(), [&](Column* c) { return c->path() == path; });
        if (found == old.end())
            return nullptr;
        Column* column = *found;
        old.erase(found);
        return column;
    };

    if (!m_alone) {
        const std::vector<std::string> paths = columnPaths(url, m_root);
        for (size_t i = 0; i + 1 < paths.size(); ++i) {
            Column* column = take(paths[i]);
            if (!column)
                column = makeColumn(paths[i]);
            column->select(paths[i + 1]);
            m_ancestors.push_back(column);
        }
        if (m_model.status() == FolderModel::Status::Listing)
            m_cover = take(paths.back());
    }
    for (Column* column : old)
        discard(column);
    m_left = {};
    updateSlots();
    // On the way out of a folder it stays the one shown, as it will be the
    // one selected; that is known once the listing is there. Not a removed one.
    if (m_alone || m_model.isRecovering() || m_model.status() != FolderModel::Status::Listing || !isInside(m_shown, url))
        setShown(url);
}

void ColumnBrowser::setShown(const std::string& path)
{
    if (m_shown == path)
        return;
    m_shown = path;
    shownPathChanged.emit();
}

void ColumnBrowser::updateSlots()
{
    m_strip->places.clear();
    int place = 0;
    for (Column* column : m_ancestors)
        m_strip->places.emplace_back(column, place++);
    m_strip->places.emplace_back(m_active, place);
    if (m_cover) {
        m_strip->places.emplace_back(m_cover, place);
        m_strip->raiseChild(m_cover);
    }
    ++place;
    if (m_child)
        m_strip->places.emplace_back(m_child, place++);
    m_strip->count = place;
    m_active->setDivided(!m_alone);
    m_reveal = true;
    m_strip->requestLayout();
    requestLayout();
}

// The path of the one selected item when it is a folder, else empty.
std::string ColumnBrowser::selectedFolder() const
{
    if (m_model.selectionCount() != 1)
        return {};
    const auto rows = m_model.selectedRows();
    const FileItemPtr item = rows.empty() ? nullptr : m_model.item(rows.front());
    return item && item->isDir && item->isLocalFile() ? item->path : std::string();
}

void ColumnBrowser::updateChild()
{
    // Until the folder is listed, what it will have selected is not known.
    if (m_model.status() == FolderModel::Status::Listing)
        return;
    const std::string path = m_alone ? std::string() : selectedFolder();
    if (path != (m_child ? m_child->path() : std::string())) {
        discard(std::exchange(m_child, nullptr));
        if (!path.empty())
            m_child = makeColumn(path);
        updateSlots();
    }
    setShown(path.empty() ? m_model.url() : path);
}

void ColumnBrowser::listed()
{
    if (m_cover) {
        FolderListView* view = m_active->view();
        view->forceLayout();
        view->setContentY(m_cover->view()->contentY());
        discard(std::exchange(m_cover, nullptr));
    }
    if (std::exchange(m_selectFirst, false) && !m_model.hasSelection() && m_model.count() > 0) {
        m_model.setSelected(0);
        m_active->view()->setCurrentIndex(0);
    }
    m_childTimer.stop();
    updateChild();
    if (const auto menu = std::exchange(m_pendingMenu, std::nullopt); menu && onContextMenu) {
        m_model.prepareContextMenu();
        onContextMenu(*menu);
    }
}

bool ColumnBrowser::moveOut()
{
    if (m_alone)
        return false;
    if (!m_ancestors.empty())
        m_model.up();
    return true;
}

bool ColumnBrowser::moveIn()
{
    if (m_alone)
        return false;
    const std::string path = selectedFolder();
    // Nothing to go to in a folder known to be empty.
    const bool empty = m_child && m_child->path() == path && m_child->model().count() == 0
            && m_child->model().status() == FolderModel::Status::Ready;
    if (path.empty() || empty)
        return true;
    m_model.setUrl(path);
    m_selectFirst = true;
    return true;
}

void ColumnBrowser::layout()
{
    const double active = double(m_ancestors.size()) * columnWidth;
    const double shown = scrollPosition().x;
    // A narrower window does not lose an active column that was in view.
    if (geometry().width != m_shownWidth && active < shown + m_shownWidth && active + columnWidth > shown)
        m_reveal = true;
    m_shownWidth = geometry().width;
    ScrollView::layout();
    if (!m_reveal || geometry().width <= 0)
        return;
    m_reveal = false;
    // The last column comes into view, as far as the active one stays in it.
    const double end = m_strip->count * columnWidth - geometry().width;
    const double x = std::min(std::max(scrollPosition().x, end), active);
    if (x != scrollPosition().x)
        setScrollPosition({x, 0});
}

bool ColumnBrowser::scroll(const ui::ScrollEvent& event)
{
    // A wheel turned over a column at its end does not move the columns.
    if (!event.precise && event.deltaX == 0 && event.value120X == 0 && !(event.modifiers & ui::ShiftModifier))
        return false;
    return ScrollView::scroll(event);
}

} // namespace fm
