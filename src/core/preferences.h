// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"

#include "base/signal.h"

#include <memory>
#include <string>
#include <vector>

namespace cutefish::base {
class Settings;
}

namespace fm {

// The browser's settings in ~/.config/cutefish/filemanager.conf, which this
// process alone writes; every window shares one instance.
class Preferences
{
public:
    enum ViewMethod {
        List = 0,
        Grid = 1,
    };

    // Sort columns, the directory model's.
    enum SortColumn {
        Name = 0,
        Size = 1,
        ModifiedTime = 2,
        Type = 3,
        OriginalPath = 7,
        DeletionTime = 8,
    };

    static Preferences& instance();
    // For tests: another file.
    explicit Preferences(const std::string& path);
    ~Preferences();

    int viewMethod() const { return m_viewMethod; }
    void setViewMethod(int method);

    int sortMode() const { return m_sortMode; }
    bool sortDesc() const { return m_sortDesc; }
    void setSort(int mode, bool descending);
    int trashSortMode() const { return m_trashSortMode; }
    bool trashSortDesc() const { return m_trashSortDesc; }
    void setTrashSort(int mode, bool descending);

    double listOriginColumnWidth() const { return m_listOriginColumnWidth; }
    double listDateColumnWidth() const { return m_listDateColumnWidth; }
    double listSizeColumnWidth() const { return m_listSizeColumnWidth; }
    double listTypeColumnWidth() const { return m_listTypeColumnWidth; }
    void setListColumnWidths(double origin, double date, double size, double type);

    int maximumIconSize() const { return m_maximumIconSize; }
    int minimumIconSize() const { return m_minimumIconSize; }
    double gridIconSize() const { return m_gridIconSize; }
    void setGridIconSize(double size);

    // The width new windows open their sidebar at.
    double sidebarWidth() const { return m_sidebarWidth; }
    void setSidebarWidth(double width);

    bool showDetailsPane() const { return m_showDetailsPane; }
    void setShowDetailsPane(bool show);
    static constexpr double kDefaultDetailsPaneWidth = 310;
    double detailsPaneWidth() const { return m_detailsPaneWidth; }
    void setDetailsPaneWidth(double width);

    // In every folder, the desktop's included.
    bool showHiddenFiles() const { return m_showHiddenFiles; }
    void setShowHiddenFiles(bool show);

    // [Network] recentServers, newest first, at most ten.
    std::vector<std::string> recentServers() const;
    void addRecentServer(const std::string& address);

    // [Launchers] trusted: launchers outside the application folders that the
    // user agreed to run, by the digest of their path and contents, newest first.
    bool trustsLauncher(const std::string& digest) const;
    void trustLauncher(const std::string& digest);

    // Any of the above changed.
    // Changes stay in memory, the file untouched (tools and tests).
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; }

    base::Signal<> changed;

private:
    void save();

    std::unique_ptr<base::Settings> m_settings;
    bool m_readOnly = false;
    int m_viewMethod = Grid;
    int m_sortMode = Name;
    bool m_sortDesc = false;
    int m_trashSortMode = DeletionTime;
    bool m_trashSortDesc = true;
    double m_listOriginColumnWidth = 200;
    double m_listDateColumnWidth = 180;
    double m_listSizeColumnWidth = 96;
    double m_listTypeColumnWidth = 150;
    int m_maximumIconSize = 256;
    int m_minimumIconSize = 64;
    double m_gridIconSize = 64;
    double m_sidebarWidth = 190;
    bool m_showHiddenFiles = false;
    bool m_showDetailsPane = false;
    double m_detailsPaneWidth = kDefaultDetailsPaneWidth;
};

} // namespace fm
