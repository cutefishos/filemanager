// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "views/folderview.h"

#include <map>
#include <vector>

namespace fm {

class ListHeader;
class ListRow;

// The list's columns and their widths, which narrow
// windows drop before they squeeze the name.
struct ListColumns
{
    double availableWidth = 0;
    bool trash = false;
    // The name alone, without the other columns at any width.
    bool nameOnly = false;
    double originWidth = 200;
    double dateWidth = 180;
    double sizeWidth = 96;
    double typeWidth = 150;

    static constexpr double minimumNameWidth = 180;
    static constexpr double minimumWidth = 64;
    static constexpr double cellPadding = 10;
    static constexpr int iconSize = 22;

    static double rowHeight();
    static double headerHeight();

    bool showOrigin() const;
    bool showDate() const;
    bool showSize() const;
    bool showType() const;
    double nameWidth() const;
    double originX() const { return nameWidth(); }
    double dateX() const { return originX() + (showOrigin() ? originWidth : 0); }
    double sizeX() const { return dateX() + (showDate() ? dateWidth : 0); }
    double typeX() const { return sizeX() + (showSize() ? sizeWidth : 0); }

    int dateSortMode() const { return trash ? 8 : 2; }

    bool operator==(const ListColumns&) const = default;
};

// Rows of name, dates, size and kind under a column
// header that sorts and resizes; rows scroll beneath the header. As one
// column of the columns view it shows the names alone, without the header,
// and marks the folders with a chevron.
class FolderListView : public FolderView
{
public:
    enum class Style {
        Details,
        Column,
    };

    explicit FolderListView(FolderModel& model, Style style = Style::Details);
    ~FolderListView() override;

    double headerHeight() const override;
    const ListColumns& columns() const { return m_columns; }
    void sortBy(int mode);
    void setColumnWidth(int column, double width, bool save);

    void revealIndex(int index) override;
    void retranslate() override;
    double leftMargin() const { return 6; }
    double rightMargin() const { return 12; }
    // The content's top above the first row: under the bars and the header.
    double topMargin() const { return headerHeight() + 2; }
    double bottomMargin() const { return 6 + bottomInset(); }
    ui::RectF rowRect(int index) const;

    // Selected rows in grey, for a column the keys do not go to.
    void setMutedSelection(bool muted) { m_mutedSelection = muted; }
    bool mutedSelection() const { return m_mutedSelection; }

    // For the rows.
    bool isDropTarget(int index) const { return dropTargetIndex() == index; }
    bool dropAllowed() const { return dropTargetAllowed(); }
    int renamingIndex() const { return isRenaming() ? currentIndex() : -1; }

protected:
    int indexAt(ui::PointF content) const override;
    bool hitsItem(int index, ui::PointF content) const override;
    int dropRowAt(ui::PointF content) const override;
    void rectangleSelect(const ui::RectF& band) override;
    std::optional<ui::RectF> labelRect(int index) const override;
    void updateItems() override;
    bool navigate(const ui::KeyEvent& event) override;
    double minimumContentHeight() const override;
    std::optional<ui::RectF> dragRect(int index) const override;
    void forEachItemView(const std::function<void(int index, ui::View* item)>& visit) const override;
    void paintDragItem(int index, ui::Painter& painter, const ui::RectF& rect) override;
    void layout() override;

private:
    void moveCurrentIndex(int index, uint32_t modifiers);
    void loadColumns();

    ListColumns m_columns;
    // Null in a column.
    ListHeader* m_header = nullptr;
    bool m_mutedSelection = false;
    std::map<int, ListRow*> m_rows;
    std::vector<ListRow*> m_spare;
    base::Subscription m_preferences;
};

} // namespace fm
