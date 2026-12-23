// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "model/foldermodel.h"
#include "views/listview.h"

#include "base/url.h"
#include "ui/application.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>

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
