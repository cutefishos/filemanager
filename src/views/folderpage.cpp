// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "views/folderpage.h"
#include "views/previewclient.h"
#include "core/mounts.h"
#include "core/preferences.h"
#include "core/standardfolders.h"
#include "model/foldermodel.h"
#include "views/columnbrowser.h"
#include "views/gridview.h"
#include "views/listview.h"
#include "views/pathbar.h"
#include "views/style.h"

#include "base/event_loop.h"
#include "base/i18n.h"
#include "base/url.h"
#include "ui/header_backdrop.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/painter.h"
#include "ui/shortcut_convention.h"
#include "ui/cell_layout.h"
#include "ui/theme.h"

#include <algorithm>

using cutefish::i18n::format;
using cutefish::i18n::tr;

namespace fm {

static constexpr double kSmallSpacing = 6;
static constexpr double kLargeSpacing = 12;

// A place's local path; empty for none, or one the columns do not show.
static std::string placePath(const std::string& place)
{
    const auto local = place.empty() ? std::nullopt : base::url::toLocalFile(FolderModel::resolve(place));
    return local && !local->empty() ? cleanPath(*local) : std::string();
}

FolderPage::FolderPage(FolderModelHost* host, const Start& start)
    : m_host(host)
    , m_model(std::make_unique<FolderModel>(host))
    , m_preview(std::make_unique<PreviewClient>())
    , m_columnsRoot(placePath(start.columnsRoot))
{
    setName("folderPage");
    setClipsChildren(true);

    m_noResults = addChild<ui::Label>(tr("No Results"));
    m_noResults->setFontSize(15 * 4.0 / 3);
    m_noResults->setVisible(false);

    FolderModel& model = *m_model;
    const auto applySort = [this] {
        const Preferences& preferences = Preferences::instance();
        const bool trash = m_model->isTrash();
        m_model->setSortMode(trash ? preferences.trashSortMode() : preferences.sortMode());
        m_model->setSortDesc(trash ? preferences.trashSortDesc() : preferences.sortDesc());
    };
    m_subscriptions.push_back(Preferences::instance().changed.connect([this, applySort] {
        applySort();
        // Out of the columns mode, into the folder it shows, as the path says.
        if (m_columns && wantedViewMethod() != m_viewMethod && shownUrl() != currentUrl())
            m_model->setUrl(shownUrl());
        if (wantedViewMethod() != m_viewMethod)
            createView();
    }));
    m_subscriptions.push_back(MountsClient::instance().mountsChanged.connect([this] {
        // The window may open before the mount is listed.
        if (!m_arrangement)
            loadArrangement();
    }));
    m_subscriptions.push_back(model.urlChanged.connect([this, applySort] {
        watchFolder();
        applySort();
        loadArrangement();
        // Out of the place the columns started from, they start by themselves.
        if (!m_columnsRoot.empty()
            && ColumnBrowser::columnPaths(currentUrl(), m_columnsRoot).front() != m_columnsRoot)
            m_columnsRoot.clear();
        if (m_columns)
            m_columns->setRoot(m_columnsRoot);
        updateViewMethod();
        if (m_view) {
            m_view->reset();
            m_pendingViewPosition = m_model->viewPosition();
            focusView();
        }
        currentUrlChanged.emit();
    }));
    m_subscriptions.push_back(model.aboutToLeaveFolder.connect([this] {
        // Left again before the offset was reached: it still stands.
        if (m_view)
            m_model->setViewPosition(std::isnan(m_pendingViewPosition) ? m_view->contentY() : m_pendingViewPosition);
        m_pendingViewPosition = NAN;
    }));
    m_subscriptions.push_back(model.listingCompleted.connect([this] {
        restoreViewPosition(true);
        requestLayout();
    }));
    m_subscriptions.push_back(model.countChanged.connect([this] {
        restoreViewPosition(false);
        requestLayout();
    }));
    // An item asked for, such as one shown in its folder, wins over the saved offset.
    m_subscriptions.push_back(model.scrollToItem.connect([this](int) {
        m_pendingViewPosition = NAN;
    }));
    // Not a new location: the path editor keeps the keys while the scope changes.
    m_subscriptions.push_back(model.searchChanged.connect([this] {
        updateViewMethod();
        requestLayout();
    }));
    m_subscriptions.push_back(model.openTabRequested.connect([this](const std::string& url) {
        if (onOpenInNewTab)
            onOpenInNewTab(url);
    }));

    // Read before the window opened, for its size.
    if (start.arrangement && start.arrangement->url == start.url) {
        m_arrangement = start.arrangement;
        m_arrangementUrl = start.url;
    }
    createView();

    m_model->setUrl(start.url.empty() ? FolderModel::resolve("~") : start.url);
    if (!start.back.empty() || !start.forward.empty())
        m_model->restoreHistory(start.back, start.forward);
    if (!start.selection.empty())
        m_model->selectUrlsWhenListed(start.selection);
    if (!start.extract.empty())
        m_model->extractArchive(start.extract);
    applySort();
}

FolderPage::~FolderPage() = default;

void FolderPage::watchFolder()
{
    m_folderWatches.clear();
    // Moving an ancestor to the trash leaves the watched child unchanged.
    for (std::string path = currentUrl(); path.starts_with('/') && path != "/"; path = parentPath(path)) {
        m_folderWatches.push_back(base::FileWatch::directory(path, [this](const std::string& name) {
            if (name.empty())
                folderRemoved.emit();
        }));
    }
}

void FolderPage::activatePreview()
{
    m_preview->activate();
}

std::string FolderPage::currentUrl() const
{
    return m_model->url();
}

std::string FolderPage::shownUrl() const
{
    if (!m_model->searchText().empty())
        return m_model->searchFolder();
    return m_columns ? m_columns->shownPath() : currentUrl();
}

std::string FolderPage::folderName() const
{
    return m_model->folderName();
}

std::string FolderPage::tabTitle() const
{
    if (!m_model->searchText().empty())
        return format(tr("Searching “{text}”"), {{"text", m_model->searchText()}});
    return FolderModel::folderName(shownUrl());
}

// Under search results, where the selected result is.
// A crumb opens its folder; the result's own crumb opens its folder with it
// selected. Presses on it do not reach the rows scrolling beneath.
class SearchPathStrip : public ui::View
{
public:
    explicit SearchPathStrip(FolderPage* page)
        : m_page(page)
    {
        m_crumbs = addChild<Breadcrumbs>(false);
        m_crumbs->onItemClicked = [this](const std::string& path) {
            if (path == m_path)
                m_page->model().showInFolder();
            else
                m_page->openUrl(path);
        };
    }

    void setBackdrop(ui::ScrollView* view)
    {
        if (m_backdrop) {
            std::shared_ptr<View> old = takeChild(m_backdrop);
            base::EventLoop::current()->post([old] {});
        }
        m_backdrop = addChild<ui::HeaderBackdrop>(view, ui::HeaderBackdrop::Edge::Bottom);
        m_backdrop->setSeparatorVisible(false);
        raiseChild(m_crumbs);
    }

    void update()
    {
        m_path = m_page->model().selectedPath();
        m_crumbs->setCrumbs(m_path.empty() ? std::vector<Crumb>() : pathCrumbs(base::url::fromLocalFile(m_path)));
        m_crumbs->setVisible(!m_path.empty());
        requestLayout();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const ui::RectF rect = localRect();
        if (m_backdrop) {
            m_backdrop->setBaseColor(ui::Theme::current().secondBackground);
            m_backdrop->setGeometry(rect);
        }
        // Crumb text then starts where the scope bar's label does.
        m_crumbs->setGeometry({kSmallSpacing / 2, 0, std::max(0.0, rect.width - kSmallSpacing / 2 - kLargeSpacing),
                               rect.height});
    }

private:
    FolderPage* m_page;
    Breadcrumbs* m_crumbs;
    ui::HeaderBackdrop* m_backdrop = nullptr;
    std::string m_path;
};

void FolderPage::retranslate()
{
    m_noResults->setText(tr("No Results"));
    m_model->retranslate();
    if (m_view)
        m_view->retranslate();
    m_pathStrip->update();
    requestLayout();
}

int FolderPage::wantedViewMethod() const
{
    if (m_arrangement)
        return Preferences::Grid;
    const int method = Preferences::instance().viewMethod();
    // The trash, servers' folders and search results are in no folder the
    // columns could show, and are told apart by more than their names.
    const std::string url = m_model->url();
    if (method == Preferences::Columns
        && ((!url.empty() && !url.starts_with('/')) || !m_model->searchText().empty()))
        return Preferences::List;
    return method;
}

// Another folder or a search may ask for another view. The keys stay where
// they are, such as in the search field.
void FolderPage::updateViewMethod()
{
    if (!m_view || wantedViewMethod() == m_viewMethod)
        return;
    const bool focused = m_view->contentView()->hasFocus();
    createView(focused);
}

void FolderPage::loadArrangement()
{
    const std::string url = m_model->url();
    if (url == m_arrangementUrl && (m_arrangement || m_arrangementJob.isPending()))
        return;
    m_arrangementUrl = url;
    m_arrangementJob = {};
    const bool had = bool(m_arrangement);
    m_arrangement.reset();
    if (had) {
        if (wantedViewMethod() != m_viewMethod)
            createView();
        else if (auto* grid = dynamic_cast<FolderGridView*>(m_view))
            grid->setArrangement(nullptr);
        arrangementChanged.emit();
    }

    // Only the root of a mounted disk image keeps the arrangement it was
    // made with; reading it may wait on the image, so it is read on the pool.
    // Local folders go by their path, others by their URL.
    const auto local = url.starts_with('/') ? std::optional<std::string>(url) : base::url::toLocalFile(url);
    if (!local)
        return;
    const auto trimmed = [](std::string path) {
        while (path.size() > 1 && path.ends_with('/'))
            path.pop_back();
        return path;
    };
    const std::string folder = trimmed(*local);
    const MountsClient::Mount mount = MountsClient::instance().mountAt(folder);
    if (!mount.id.starts_with("file:") || trimmed(mount.path) != folder)
        return;
    m_arrangementJob = base::runInThread(
            [url, folder] { return ArrangedFolder::read(url, folder); },
            // The job goes with the page, and its answer with it.
            [this](std::shared_ptr<const ArrangedFolder> arranged) {
                if (!arranged || arranged->url != m_model->url())
                    return;
                m_arrangement = std::move(arranged);
                if (wantedViewMethod() != m_viewMethod)
                    createView();
                else if (auto* grid = dynamic_cast<FolderGridView*>(m_view))
                    grid->setArrangement(m_arrangement);
                arrangementChanged.emit();
            });
}

void FolderPage::createView(bool focus)
{
    m_viewMethod = wantedViewMethod();
    m_model->setActsInSelectedFolder(m_viewMethod == Preferences::Columns);
    if (m_view) {
        std::shared_ptr<View> old = takeChild(m_columns ? static_cast<View*>(m_columns) : m_view);
        base::EventLoop::current()->post([old] {});
        m_columns = nullptr;
    }

    FolderView* view;
    if (m_viewMethod == Preferences::List)
        view = addChild<FolderListView>(*m_model);
    else if (m_viewMethod == Preferences::Columns)
        view = createColumns();
    else
        view = addChild<FolderGridView>(*m_model);
    if (auto* grid = dynamic_cast<FolderGridView*>(view))
        grid->setArrangement(m_arrangement);
    view->setBottomCornerRadius(ui::Theme::current().windowRadius);
    m_view = view;
    m_preview->attach(m_model.get(), view);
    view->onContextMenu = [this](ui::PointF position) {
        if (onContextMenu)
            onContextMenu(position);
    };
    view->onKeyPressed = [this](const ui::KeyEvent& event) { return handleKey(event); };

    // Inside the view, so the list's column header stays above the blur.
    m_backdrop = nullptr;
    if (!m_columns) {
        m_backdrop = view->addChild<ui::HeaderBackdrop>(view);
        m_backdrop->setBaseColor(ui::Theme::current().secondBackground);
        m_backdrop->setSeparatorVisible(m_viewMethod != Preferences::List);
    }
    if (!m_pathStrip) {
        m_pathStrip = addChild<SearchPathStrip>(this);
        m_subscriptions.push_back(m_model->selectionChanged.connect([this] { m_pathStrip->update(); }));
    }
    m_pathStrip->setBackdrop(view);
    raiseChild(m_pathStrip);
    raiseChild(m_noResults);
    requestLayout();
    if (focus)
        focusView();
    shownUrlChanged.emit();
}

FolderView* FolderPage::createColumns()
{
    m_columns = addChild<ColumnBrowser>(m_host, *m_model, m_columnsRoot);
    m_columns->onActivated = [this](const std::string& path, const std::vector<std::string>& selection) {
        if (path != currentUrl())
            m_model->setUrl(path);
        if (selection.empty())
            m_model->clearSelection();
        else
            m_model->selectUrlsWhenListed(selection);
        focusView();
    };
    m_shownChanged = m_columns->shownPathChanged.connect([this] { shownUrlChanged.emit(); });
    m_columns->onContextMenu = [this](ui::PointF position) {
        if (onContextMenu)
            onContextMenu(position);
    };
    return m_columns->activeView();
}

void FolderPage::setHeaderHeight(double height)
{
    if (m_headerHeight == height)
        return;
    m_headerHeight = height;
    requestLayout();
}

void FolderPage::layout()
{
    const ui::RectF rect = localRect();
    const bool searching = !m_model->searchText().empty();
    if (m_columns) {
        m_columns->setGeometry(rect);
        m_columns->setInsets(m_headerHeight, searching ? 28 : 0);
    } else if (m_view) {
        m_view->setGeometry(rect);
        if (m_viewMethod == Preferences::List)
            m_view->setTopInset(m_headerHeight + kSmallSpacing);
        else
            m_view->setTopInset(m_headerHeight);
        m_backdrop->setBaseColor(ui::Theme::current().secondBackground);
        m_backdrop->setVisible(m_view->topInset() > 0);
        m_backdrop->setGeometry({0, 0, rect.width, m_view->headerHeight()});
        m_view->setBottomInset(searching ? 28 : 0);
    }
    if (m_view) {
        m_pathStrip->setVisible(searching);
        m_pathStrip->setGeometry({0, rect.height - 28, rect.width, 28});
    }

    const FolderModel& model = *m_model;
    m_noResults->setVisible(!model.searchText().empty() && model.status() == FolderModel::Status::Ready
                            && model.count() == 0 && !model.searchBusy());
    const ui::SizeF size = m_noResults->sizeHint();
    m_noResults->setGeometry({ui::rounding::centeredStart(rect.width, size.width),
                              ui::rounding::centeredStart(rect.height, size.height), size.width, size.height});
}

void FolderPage::paint(ui::Painter& painter)
{
    painter.fillRect(localRect(), ui::Theme::current().secondBackground);
}

void FolderPage::openFrom(const std::string& root, const std::string& url)
{
    m_columnsRoot = placePath(root);
    // Another folder brings its columns itself.
    if (m_columns && FolderModel::resolve(url) == m_model->resolvedUrl()) {
        m_columns->setRoot(m_columnsRoot);
        m_columns->rebuild();
    }
    openUrl(url);
}

void FolderPage::openUrl(const std::string& url)
{
    // The current folder asked for while a folder in it shows: back to it alone.
    if (m_columns && FolderModel::resolve(url) == m_model->resolvedUrl())
        m_model->clearSelection();
    m_model->setUrl(url);
    focusView();
}

void FolderPage::focusView()
{
    if (isVisible() && m_view && m_view->contentView())
        m_view->contentView()->setFocus();
}

void FolderPage::goBack()
{
    m_model->goBack();
}

void FolderPage::goForward()
{
    m_model->goForward();
}

// Rows arrive in batches: the saved offset is applied as soon as it is in
// reach, so the folder does not first show its top, and the nearest one
// once the listing is complete.
void FolderPage::restoreViewPosition(bool complete)
{
    if (std::isnan(m_pendingViewPosition) || !m_view)
        return;

    m_view->forceLayout();
    const double maximum = m_view->maximumContentY();
    if (!complete && m_pendingViewPosition > maximum)
        return;
    m_view->setContentY(std::clamp(m_pendingViewPosition, 0.0, maximum));
    m_pendingViewPosition = NAN;
}

// The view's keys before the view itself.
bool FolderPage::handleKey(const ui::KeyEvent& event)
{
    if (m_preview->filterKey(event))
        return true;

    FolderModel& model = *m_model;
    const uint32_t modifiers = event.modifiers;
    const uint32_t key = event.key;
    const bool control = modifiers & ui::ControlModifier;

    if (key == ui::key::Space && modifiers == ui::NoModifier) {
        if (!event.repeat)
            m_preview->toggle();
        return true;
    }

    if (ui::commandKeys()) {
        // Command reaches us as Ctrl; outside text fields these go to the file view.
        if (modifiers == ui::ControlModifier) {
            switch (key) {
            case ui::key::BackSpace:
                model.keyDeletePress();
                return true;
            case ui::key::Up:
                model.up();
                return true;
            case ui::key::Down:
                model.openSelected();
                return true;
            case '[':
                model.goBack();
                return true;
            case ']':
                model.goForward();
                return true;
            case 'i':
                model.openPropertiesDialog();
                return true;
            default:
                break;
            }
        }
        // Command+Shift+.; Shift makes the key ">" on most layouts.
        if (modifiers == (ui::ControlModifier | ui::ShiftModifier) && (key == '.' || key == '>')) {
            model.setShowHiddenFiles(!model.showHiddenFiles());
            return true;
        }
    }

    // Alt+Up, Alt+Left, Alt+Right and Alt+Enter, as in other file managers.
    if (modifiers == ui::AltModifier) {
        switch (key) {
        case ui::key::Up:
            model.up();
            return true;
        case ui::key::Left:
            model.goBack();
            return true;
        case ui::key::Right:
            model.goForward();
            return true;
        case ui::key::Return:
        case ui::key::KeypadEnter:
            model.openPropertiesDialog();
            return true;
        default:
            break;
        }
    }

    if (m_columns && modifiers == ui::NoModifier) {
        if (key == ui::key::Left && m_columns->moveOut())
            return true;
        if (key == ui::key::Right && m_columns->moveIn())
            return true;
    }

    if (key == ui::key::Return || key == ui::key::KeypadEnter) {
        model.openSelected();
    } else if (key == 'c' && control) {
        model.copy();
    } else if (key == 'x' && control) {
        model.cut();
    } else if (key == 'w' && control) {
        if (onCloseRequested)
            onCloseRequested();
    } else if (key == 'v' && control) {
        model.paste();
    } else if (key == style::key::F2) {
        model.requestRename.emit();
    } else if (key == 'l' && control) {
        if (onRequestPathEditor)
            onRequestPathEditor();
    } else if (key == 'a' && control) {
        model.selectAll();
    } else if (key == ui::key::BackSpace) {
        model.up();
    } else if (key == ui::key::Delete) {
        if (modifiers == ui::ShiftModifier && !model.isTrash() && model.action("trash").enabled)
            model.openDeleteDialog();
        else
            model.keyDeletePress();
    } else if (key == style::key::F5) {
        model.refresh();
    } else if (key == 'h' && control) {
        model.setShowHiddenFiles(!model.showHiddenFiles());
    } else if (key == 'z' && control) {
        if (modifiers & ui::ShiftModifier)
            model.redo();
        else
            model.undo();
    } else {
        if (key >= 'a' && key <= 'z' && !control)
            model.keyboardSearch(event.text);
        // The event still reaches the view.
        return false;
    }
    // Taken here, before the view sees the key.
    return true;
}

} // namespace fm
