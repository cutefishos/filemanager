// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "core/fileitem.h"
#include "dialogs/propertiesdialog.h"

#include "base/url.h"
#include "ui/application.h"
#include "ui/label.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <memory>

using namespace cutefish;

extern ui::Application* s_app;

static ui::Label* findLabel(ui::View* view, const std::string& text)
{
    if (auto* label = dynamic_cast<ui::Label*>(view); label && label->text() == text)
        return label;
    for (const auto& child : view->children()) {
        if (ui::Label* found = findLabel(child.get(), text))
            return found;
    }
    return nullptr;
}

static double rightmostVisibleLeaf(ui::View* view)
{
    if (!view->isVisible())
        return 0;
    bool hasVisibleChild = false;
    double rightmost = 0;
    for (const auto& child : view->children()) {
        if (!child->isVisible())
            continue;
        hasVisibleChild = true;
        rightmost = std::max(rightmost, rightmostVisibleLeaf(child.get()));
    }
    if (!hasVisibleChild) {
        const ui::PointF right = view->mapToWindow({view->geometry().width, 0});
        return right.x;
    }
    return rightmost;
}

// Expanding Permissions widens an auto-sized properties dialog so the
// revealed rows keep the same right margin as the left.
TEST(PropertiesTest, ExpandingPermissionsKeepsRightMargin)
{
    fmtest::TemporaryDir directory;
    ASSERT_TRUE(directory.isValid());
    const std::string path = directory.filePath("a.txt");
    {
        std::ofstream out(path);
        out << "hi";
    }

    auto item = std::make_shared<fm::FileItem>();
    item->url = base::url::fromLocalFile(path);
    item->name = "a.txt";
    item->path = path;
    item->mimeType = "text/plain";
    item->size = 2;

    fm::PropertiesDialog dialog({item});
    dialog.show();
    ui::Window* window = dialog.window();
    ASSERT_NE(window, nullptr);
    window->grab();

    ui::Label* permissionsLabel = findLabel(window->contentView(), "Permissions");
    ASSERT_NE(permissionsLabel, nullptr);
    const double leftMargin = permissionsLabel->parent()->mapToWindow({0, 0}).x;
    EXPECT_GE(leftMargin, 18.0);

    const ui::PointF clickPos = permissionsLabel->mapToWindow(
            {permissionsLabel->geometry().width / 2, permissionsLabel->geometry().height / 2});
    ui::TestInput::press(*window, clickPos);
    ui::TestInput::release(*window, clickPos);
    window->grab();

    ui::Label* execLabel = findLabel(window->contentView(), "Allow running as a program");
    ASSERT_NE(execLabel, nullptr);
    EXPECT_TRUE(execLabel->isVisible());

    const double windowWidth = window->size().width;
    const double execRight = execLabel->mapToWindow({execLabel->geometry().width, 0}).x;
    EXPECT_GE(windowWidth - execRight, leftMargin - 0.5);

    // Check every visible leaf inside the dialog content (excluding the window header).
    ui::View* content = permissionsLabel->parent()->parent();
    ASSERT_NE(content, nullptr);
    const double contentRight = rightmostVisibleLeaf(content);
    EXPECT_GE(windowWidth - contentRight, leftMargin - 0.5);
}
