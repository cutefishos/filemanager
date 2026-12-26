// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"

#include "ui/view.h"

namespace cutefish::ui {
class HeaderButton;
}

namespace fm {

class ViewModeButtons : public ui::View
{
public:
    ViewModeButtons();

    void retranslate();
    // The trash has no columns: their button goes, and the list stands in.
    void updateMode(bool arranged, bool trash);
    ui::SizeF sizeHint() const override;
    ui::RectF visualRect() const override;

protected:
    void layout() override;
    void paint(ui::Painter& painter) override;

private:
    ui::HeaderButton* m_icons;
    ui::HeaderButton* m_list;
    ui::HeaderButton* m_columns;
};

} // namespace fm
