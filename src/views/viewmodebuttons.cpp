// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "views/viewmodebuttons.h"
#include "core/preferences.h"

#include "base/i18n.h"
#include "ui/header_button.h"
#include "ui/header_button_group.h"
#include "ui/painter.h"
#include "ui/path.h"
#include "ui/theme.h"
#include "ui/window.h"
#include "ui/window_controls.h"

#include <algorithm>
#include <cmath>

namespace fm {

using cutefish::i18n::tr;

static constexpr double kHeight = ui::HeaderButtonGroup::kSegment;
static constexpr double kInset = 3;
static constexpr double kItemWidth = 28;
static constexpr double kGap = 4;
static constexpr double kEndPadding = kInset - kGap / 2;

class ViewModeButton : public ui::HeaderButton
{
public:
    explicit ViewModeButton(Preferences::ViewMethod mode)
        : ui::HeaderButton({}, kHeight)
        , m_mode(mode)
    {
        setTracksHover(true);
        if (mode == Preferences::List) {
            for (double y : {-4.0, 0.0, 4.0}) {
                m_dots.addEllipse({-6, y - 0.8, 1.6, 1.6});
                m_outline.moveTo(-2.5, y);
                m_outline.lineTo(5.5, y);
            }
        }
    }

protected:
    void paint(ui::Painter& painter) override
    {
        const ui::RectF plate = localRect().shrunk({kGap / 2, kInset, kGap / 2, kInset});
        painter.save();
        painter.clipRoundedRect(plate, plate.height / 2);
        paintSegment(painter);
        const bool dark = window() ? window()->headerDarkMode() : ui::Theme::current().darkMode;
        const bool active = window() && window()->isActive();
        const ui::Color ink = ui::window_controls::inkColor(dark, active || isHovered());
        const ui::Rect bounds = painter.snappedRect(plate);
        painter.multiplyOpacity(isEnabled() ? 0.76 : 0.27);
        if (m_mode == Preferences::Grid) {
            paintGrid(painter, bounds, ink);
        } else if (m_mode == Preferences::Columns) {
            paintColumns(painter, bounds, ink);
        } else {
            painter.translate({(bounds.x + bounds.width / 2.0) / painter.scale() - painter.offset().x,
                               (bounds.y + bounds.height / 2.0) / painter.scale() - painter.offset().y});
            painter.strokePath(m_outline, ink, 0.9);
            painter.fillPath(m_dots, ink);
        }
        painter.restore();
    }

private:
    static void paintGrid(ui::Painter& painter, ui::Rect bounds, ui::Color ink)
    {
        const double scale = painter.scale();
        const int size = int(std::round(12 * scale));
        const int tile = int(std::round(5 * scale));
        const int left = bounds.x + (bounds.width - size) / 2;
        const int top = bounds.y + (bounds.height - size) / 2;
        const int stroke = painter.borderWidth(0.9);
        // Keep the same ink coverage when the border rounds up to whole device pixels.
        painter.multiplyOpacity(std::min(1.0, 0.9 * scale / stroke));
        for (int y : {top, top + size - tile}) {
            for (int x : {left, left + size - tile}) {
                const ui::RectF box {x / scale - painter.offset().x, y / scale - painter.offset().y,
                                     tile / scale, tile / scale};
                painter.strokeRoundedRect(box, 1.5, ink, stroke, ui::Corners::Circular);
            }
        }
    }

    // A frame split into three columns, all as wide on the device's pixels.
    static void paintColumns(ui::Painter& painter, ui::Rect bounds, ui::Color ink)
    {
        const double scale = painter.scale();
        const int stroke = painter.borderWidth(0.9);
        const int column = int(std::round(3 * scale));
        const int width = 3 * column + 4 * stroke;
        const int height = int(std::round(11 * scale));
        const int left = bounds.x + (bounds.width - width) / 2;
        const int top = bounds.y + (bounds.height - height) / 2;
        const auto box = [&](int x, int y, int w, int h) {
            return ui::RectF {x / scale - painter.offset().x, y / scale - painter.offset().y, w / scale, h / scale};
        };
        painter.multiplyOpacity(std::min(1.0, 0.9 * scale / stroke));
        painter.strokeRoundedRect(box(left, top, width, height), 1.5, ink, stroke, ui::Corners::Circular);
        for (int i = 1; i < 3; ++i)
            painter.fillRect(box(left + i * (column + stroke), top + stroke, stroke, height - 2 * stroke), ink);
    }

    Preferences::ViewMethod m_mode;
    ui::Path m_outline;
    ui::Path m_dots;
};

ViewModeButtons::ViewModeButtons()
{
    setMovesWindow(true);
    m_icons = addChild<ViewModeButton>(Preferences::Grid);
    m_icons->setName("iconsButton");
    m_list = addChild<ViewModeButton>(Preferences::List);
    m_list->setName("listButton");
    m_columns = addChild<ViewModeButton>(Preferences::Columns);
    m_columns->setName("columnsButton");
    m_icons->onClicked = [this] {
        if (!m_icons->isChecked())
            Preferences::instance().setViewMethod(Preferences::Grid);
    };
    // Standing in for the columns, the list is no new choice.
    m_list->onClicked = [this] {
        if (!m_list->isChecked())
            Preferences::instance().setViewMethod(Preferences::List);
    };
    m_columns->onClicked = [] { Preferences::instance().setViewMethod(Preferences::Columns); };
    retranslate();
}

void ViewModeButtons::retranslate()
{
    m_icons->setToolTip(tr("as Icons"));
    m_list->setToolTip(tr("as List"));
    m_columns->setToolTip(tr("as Columns"));
}

void ViewModeButtons::updateMode(bool arranged, bool trash)
{
    int method = arranged ? int(Preferences::Grid) : Preferences::instance().viewMethod();
    if (trash && method == Preferences::Columns)
        method = Preferences::List;
    if (m_columns->isVisible() == trash) {
        m_columns->setVisible(!trash);
        requestLayout();
        if (parent())
            parent()->requestLayout();
    }
    m_list->setChecked(method == Preferences::List);
    m_columns->setChecked(method == Preferences::Columns);
    // The grid also stands in for a method this version does not know.
    m_icons->setChecked(!m_list->isChecked() && !m_columns->isChecked());
    m_list->setEnabled(!arranged);
    m_columns->setEnabled(!arranged);
}

ui::SizeF ViewModeButtons::sizeHint() const
{
    return {(m_columns->isVisible() ? 3 : 2) * kItemWidth + 2 * kEndPadding, kHeight};
}

ui::RectF ViewModeButtons::visualRect() const
{
    return ui::window_controls::visualRect(localRect(), {});
}

void ViewModeButtons::layout()
{
    m_icons->setGeometry({kEndPadding, 0, kItemWidth, kHeight});
    m_list->setGeometry({kEndPadding + kItemWidth, 0, kItemWidth, kHeight});
    m_columns->setGeometry({kEndPadding + 2 * kItemWidth, 0, kItemWidth, kHeight});
}

void ViewModeButtons::paint(ui::Painter& painter)
{
    const bool dark = window() ? window()->headerDarkMode() : ui::Theme::current().darkMode;
    ui::window_controls::paintGroupPlate(painter, localRect(), dark);
}

} // namespace fm
