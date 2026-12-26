// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"

#include "base/signal.h"
#include "base/timer.h"
#include "ui/bitmap.h"
#include "ui/scroll_view.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fm {

class FolderListView;
class FolderModel;
class FolderModelHost;

// The columns view: the page's folder in the active column, the folders it is
// in to its left, and the selected folder's contents to its right. The active
// column shows the page's own model, which the menus, the history and the keys
// go by; the others list with models of their own, and a press in one asks the
// page to go to its folder.
class ColumnBrowser : public ui::ScrollView
{
public:
    static constexpr double columnWidth = 220;

    ColumnBrowser(FolderModelHost* host, FolderModel& model, const std::string& root);
    ~ColumnBrowser() override;

    // The active column's view.
    FolderListView* activeView() const;
    void setInsets(double top, double bottom);

    // The innermost folder on show: the selected one whose contents the last
    // column has, else the page's own.
    const std::string& shownPath() const { return m_shown; }
    base::Signal<> shownPathChanged;

    // The folder the columns start from while the page's is in it, such as one
    // opened from the sidebar; empty for none. Goes for the next folder.
    void setRoot(const std::string& root) { m_root = root; }
    // Shows the page's folder from its root anew.
    void rebuild();

    // The folders shown for a path, outermost first and the path's own last:
    // from the root given if the path is in it, else from the home folder, a
    // phone's or server's mount or /, whichever is nearest.
    static std::vector<std::string> columnPaths(const std::string& path, const std::string& root = {});

    // The Left and Right keys. Right goes into the selected folder, to its first
    // item; Left back to the folder around, no further than the first column.
    // False where there are no columns to move between.
    bool moveOut();
    bool moveIn();

    // Another column was pressed: its folder and what is selected in it.
    std::function<void(const std::string& path, const std::vector<std::string>& selection)> onActivated;
    // The context menu asked for in another column, once its folder is the page's.
    std::function<void(ui::PointF windowPosition)> onContextMenu;

protected:
    void layout() override;
    bool scroll(const ui::ScrollEvent& event) override;

private:
    class Column;
    class Strip;

    std::string selectedFolder() const;
    void updateChild();
    void listed();
    void updateSlots();
    void setShown(const std::string& path);
    Column* makeColumn(const std::string& path);
    void discard(Column* column);
    void activate(const std::string& path, const std::vector<std::string>& selection,
                  std::optional<ui::PointF> menu = std::nullopt);

    FolderModelHost* m_host;
    FolderModel& m_model;
    Strip* m_strip;
    Column* m_active;
    std::vector<Column*> m_ancestors;
    Column* m_child = nullptr;
    // The column that showed the page's folder until now, over the active one
    // while that lists it.
    Column* m_cover = nullptr;
    // Trash, search results and folders that open in windows have no columns
    // around them.
    bool m_alone = false;
    std::string m_root;
    std::string m_shown;
    bool m_reveal = false;
    double m_shownWidth = 0;
    double m_topInset = 0;
    double m_bottomInset = 0;

    // The active column as it was when its folder was left, for the column
    // that shows the folder from then on.
    struct Left
    {
        std::string path;
        double contentY = 0;
        ui::Bitmap image;
    };
    Left m_left;
    std::optional<ui::PointF> m_pendingMenu;
    // The folder being listed was gone into with the keys.
    bool m_selectFirst = false;
    // Selecting along a column does not list every folder passed.
    base::Timer m_childTimer;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    std::vector<base::Subscription> m_subscriptions;
};

} // namespace fm
