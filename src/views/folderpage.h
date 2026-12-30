// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"

#include "base/file_watcher.h"
#include "base/signal.h"
#include "base/thread_pool.h"
#include "ui/view.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace cutefish::ui {
class HeaderBackdrop;
class Label;
}

namespace fm {

class FolderModel;
class ColumnBrowser;
class FolderModelHost;
class FolderView;
class PreviewClient;
struct ArrangedFolder;

// One tab's folder, its model and its grid or list view,
// which runs up under the window's bars.
class FolderPage : public ui::View
{
public:
    struct Start
    {
        std::string url;
        std::vector<std::string> selection;
        std::vector<std::string> back;
        std::vector<std::string> forward;
        // A local archive to extract into the folder once the page opens.
        std::string extract;
        // The folder's arrangement, when it was read already.
        std::shared_ptr<const ArrangedFolder> arrangement;
        // Where the columns start, as columnsRoot().
        std::string columnsRoot;
    };

    FolderPage(FolderModelHost* host, const Start& start);
    ~FolderPage() override;

    FolderModel& model() const { return *m_model; }
    FolderView* view() const { return m_view; }
    std::string currentUrl() const;
    // The folder the title and the path are for: in the columns mode the
    // selected folder, whose contents show, else the current one. A search
    // begun there keeps it.
    std::string shownUrl() const;
    // The folder opened with openFrom() that the current one is in, where the
    // columns start; empty for none.
    const std::string& columnsRoot() const { return m_columnsRoot; }
    std::string folderName() const;
    // "Searching “…”" while searching, else the folder's name.
    std::string tabTitle() const;

    // The bars over the page's top: the view starts its items under them.
    void setHeaderHeight(double height);
    void openUrl(const std::string& url);
    // The same, with the columns from root on, or from where they start by
    // themselves if empty: a place in the sidebar, or a path typed.
    void openFrom(const std::string& root, const std::string& url);
    void focusView();
    void goBack();
    void goForward();
    // Quick Look follows this page while it is the window's current one.
    void activatePreview();
    // The text in the language of now; the view, its scroll position and
    // an open rename stay.
    void retranslate();

    std::function<void(const std::string& url)> onOpenInNewTab;
    std::function<void()> onCloseRequested;
    std::function<void()> onRequestPathEditor;
    std::function<void(ui::PointF windowPosition)> onContextMenu;
    base::Signal<> currentUrlChanged;
    base::Signal<> shownUrlChanged;
    base::Signal<> folderRemoved;
    // A disk image's folder as its .DS_Store arranges it, once read; null
    // for any other folder.
    const ArrangedFolder* arrangement() const { return m_arrangement.get(); }
    base::Signal<> arrangementChanged;

protected:
    void layout() override;
    void paint(ui::Painter& painter) override;

private:
    void watchFolder();
    void createView(bool focus = true);
    void updateViewMethod();
    FolderView* createColumns();
    // The grid for an arranged folder, else the preference's view.
    int wantedViewMethod() const;
    void loadArrangement();
    void restoreViewPosition(bool complete);
    bool handleKey(const ui::KeyEvent& event);

    FolderModelHost* m_host;
    std::unique_ptr<FolderModel> m_model;
    std::unique_ptr<PreviewClient> m_preview;
    FolderView* m_view = nullptr;
    // Holds the view in the columns mode, null in the others.
    ColumnBrowser* m_columns = nullptr;
    std::string m_columnsRoot;
    base::Subscription m_shownChanged;
    // Null in the columns mode, whose columns have their own.
    ui::HeaderBackdrop* m_backdrop = nullptr;
    ui::Label* m_noResults;
    class SearchPathStrip* m_pathStrip = nullptr;
    double m_headerHeight = 0;
    int m_viewMethod = -1;
    double m_pendingViewPosition = NAN;
    std::shared_ptr<const ArrangedFolder> m_arrangement;
    // The folder whose arrangement was looked for.
    std::string m_arrangementUrl;
    base::Job m_arrangementJob;
    std::vector<base::FileWatch> m_folderWatches;
    std::vector<base::Subscription> m_subscriptions;
};

} // namespace fm
