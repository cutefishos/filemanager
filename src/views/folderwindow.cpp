// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "views/colors.h"
#include "views/folderwindow.h"
#include "core/preferences.h"
#include "core/standardfolders.h"
#include "model/places.h"
#include "ops/operations.h"
#include "views/folderview.h"
#include "views/detailspane.h"
#include "views/gridview.h"
#include "dialogs/archivepasswordprompt.h"
#include "views/foldermenu.h"
#include "views/pathbar.h"
#include "views/sidebar.h"
#include "views/style.h"
#include "views/viewmodebuttons.h"

#include "base/event_loop.h"
#include "base/i18n.h"
#include "ui/about_dialog.h"
#include "ui/application.h"
#include "ui/color_provider.h"
#include "ui/progress_bar.h"
#include "ui/dialog_window.h"
#include "ui/header_button.h"
#include "ui/header_button_group.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/menu.h"
#include "ui/navigation_buttons.h"
#include "ui/painter.h"
#include "ui/shortcut_convention.h"
#include "ui/sidebar_divider.h"
#include "ui/cell_layout.h"
#include "ui/theme.h"
#include "ui/toast.h"
#include "ui/drag.h"
#include "ui/window.h"
#include "ui/window_controls.h"
#include "ui/window_header.h"
#include "ui/window_tab_bar.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>

namespace fm {

using ui::rounding::centeredStart;
using cutefish::i18n::format;
using cutefish::i18n::tr;

static constexpr double kSmallSpacing = 6;
static constexpr double kLargeSpacing = 12;
static constexpr double kButtonSize = 32;
static constexpr double kHeaderEndMargin = 19.0 / 3;
static constexpr double kButtonsTopMargin = 4;
// From the sidebar's edge to the back and forward plate.
static constexpr double kNavigationStart = 10;
static constexpr double kBarHeight = 34;
static constexpr double kMinimumWidth = 600;
static constexpr double kMinimumContentWidth = kMinimumWidth - SideBar::kDefaultWidth;
// A disk image's window when its image keeps no arrangement.
static constexpr ui::SizeF kDiskImageContentSize {640, 400};
static constexpr ui::SizeF kMinimumDiskImageSize {320, 200};
static constexpr double kNewTabButtonSize = 28;
// From the track's end and from the window's edge to the button.
static constexpr double kNewTabStartGap = 2;
static constexpr double kNewTabEndMargin = 10;
static constexpr const char* kTabMimeType = "application/x-cutefish-filemanager-tab";

// Where a search looks, home or the folder it started from.
class SearchScopeBar : public ui::View
{
public:
    SearchScopeBar()
    {
        setName("searchScopeBar");
        m_label = addChild<ui::Label>(tr("Search:"));
        m_home = addChild<ui::Label>(tr("Home"));
        m_folder = addChild<ui::Label>();
        m_folder->setElide(ui::Label::Elide::Middle);
        m_busy = addChild<ui::BusyIndicator>();
    }

    void retranslate()
    {
        m_label->setText(tr("Search:"));
        m_home->setText(tr("Home"));
        requestLayout();
    }

    void setModel(FolderModel* model, const std::string& folderName)
    {
        m_model = model;
        // TRANSLATORS: the folder a search looks in, in quotation marks.
        m_folder->setText(format(tr("“{name}”"), {{"name", folderName}}));
        requestLayout();
        requestPaint();
    }

    bool acceptsPointer() const override { return true; }

protected:
    bool folderIsHome() const
    {
        return m_model && m_model->resolvedUrl() == FolderModel::resolve("~");
    }

    void layout() override
    {
        const ui::Theme& theme = ui::Theme::current();
        const double height = geometry().height;
        const double scopeHeight = 24;
        double x = kSmallSpacing * 1.5 + kSmallSpacing;
        m_label->setColor(theme.disabledText);
        const ui::SizeF label = m_label->sizeHint();
        m_label->setGeometry({x, centeredStart(height, label.height), std::ceil(label.width), label.height});
        x += std::ceil(label.width) + kSmallSpacing;

        const bool home = folderIsHome() || (m_model && m_model->searchHome());
        const bool folder = m_model && !m_model->searchHome();
        m_homeRect = place(m_home, x, home);
        x = m_homeRect.x + m_homeRect.width + kSmallSpacing;
        m_folder->setVisible(!folderIsHome());
        if (m_folder->isVisible())
            m_folderRect = place(m_folder, x, folder, 240);
        else
            m_folderRect = {};

        m_busy->setVisible(m_model && m_model->searchBusy());
        m_busy->setGeometry({geometry().width - kLargeSpacing - 16, centeredStart(height, 16), 16, 16});
        (void)scopeHeight;
    }

    ui::RectF place(ui::Label* label, double x, bool selected, double maximum = 0)
    {
        const ui::Theme& theme = ui::Theme::current();
        const double height = geometry().height;
        const ui::SizeF hint = label->sizeHint();
        double width = std::ceil(hint.width + kLargeSpacing * 2);
        if (maximum > 0)
            width = std::min(width, maximum);
        label->setColor(selected ? theme.highlight : theme.text);
        const double textWidth = std::min(hint.width, width - kLargeSpacing * 2);
        const ui::RectF rect {x, centeredStart(height, 24), width, 24};
        label->setGeometry({rect.x + centeredStart(width, textWidth), rect.y + centeredStart(24, hint.height),
                            textWidth, hint.height});
        return rect;
    }

    void paint(ui::Painter& painter) override
    {
        const auto plate = [&](const ui::RectF& rect, bool selected, int index) {
            ui::Color fill {0, 0, 0, 0};
            if (selected)
                fill = ui::color(FmColor::SearchScopeSelected);
            else if (m_pressed == index)
                fill = style::textAlpha(0.1);
            else if (m_hovered == index)
                fill = style::textAlpha(0.05);
            if (fill.a)
                painter.drawSmoothRectangle(rect, rect.height / 2, fill);
        };
        plate(m_homeRect, folderIsHome() || (m_model && m_model->searchHome()), 0);
        if (m_folder->isVisible())
            plate(m_folderRect, m_model && !m_model->searchHome(), 1);
    }

    int scopeAt(ui::PointF point) const
    {
        if (m_homeRect.contains(point))
            return 0;
        if (m_folder->isVisible() && m_folderRect.contains(point))
            return 1;
        return -1;
    }

    void hoverMove(const ui::PointerEvent& event) override
    {
        const int hovered = scopeAt(event.position);
        if (hovered != m_hovered) {
            m_hovered = hovered;
            requestPaint();
        }
    }
    void pointerMove(const ui::PointerEvent& event) override { hoverMove(event); }
    void pointerLeave() override
    {
        m_hovered = -1;
        requestPaint();
    }
    void pointerPress(const ui::PointerEvent& event) override
    {
        m_pressed = scopeAt(event.position);
        requestPaint();
    }
    void pointerRelease(const ui::PointerEvent& event) override
    {
        const int pressed = m_pressed;
        m_pressed = -1;
        requestPaint();
        if (pressed < 0 || pressed != scopeAt(event.position) || !m_model)
            return;
        m_model->setSearchHome(pressed == 0);
        requestLayout();
    }

private:
    FolderModel* m_model = nullptr;
    ui::Label* m_label;
    ui::Label* m_home;
    ui::Label* m_folder;
    ui::BusyIndicator* m_busy;
    ui::RectF m_homeRect;
    ui::RectF m_folderRect;
    int m_hovered = -1;
    int m_pressed = -1;
};

// "Trash" and its Empty button.
class TrashBar : public ui::View
{
public:
    TrashBar()
    {
        setName("trashBar");
        m_title = addChild<ui::Label>(tr("Trash"));
        m_title->setWeight(600);
        // TRANSLATORS: a button that empties the Trash.
        m_empty = addChild<ui::DialogButton>(tr("Empty"));
        m_empty->setName("emptyTrashButton");
        for (const auto& child : m_empty->children()) {
            if (auto* label = dynamic_cast<ui::Label*>(child.get()))
                label->setFontSize(0);
        }
        m_empty->onClicked = [this] {
            if (m_model)
                m_model->emptyTrash();
        };
    }

    void retranslate()
    {
        m_title->setText(tr("Trash"));
        m_empty->setText(tr("Empty"));
        requestLayout();
    }

    void setModel(FolderModel* model)
    {
        m_model = model;
        requestLayout();
    }

    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double height = geometry().height;
        const ui::SizeF title = m_title->sizeHint();
        m_title->setGeometry({kSmallSpacing * 1.5 + kSmallSpacing, centeredStart(height, title.height),
                              std::ceil(title.width), title.height});
        const ui::SizeF button = m_empty->sizeHint();
        const double width = std::ceil(button.width);
        m_empty->setGeometry({geometry().width - kLargeSpacing - width, centeredStart(height, 24), width, 24});
        m_empty->setEnabled(m_model && m_model->count() > 0);
    }

private:
    FolderModel* m_model = nullptr;
    ui::Label* m_title;
    ui::DialogButton* m_empty;
};

// The header's own part: back, forward, the path bar, view mode and search, from the
// sidebar's edge; in a disk image's window, the volume's name alone.
class HeaderRow : public ui::View
{
public:
    explicit HeaderRow(ui::WindowHeader* header)
        : m_header(header)
    {
        navigation = addChild<ui::NavigationButtons>();
        back = navigation->back();
        back->setName("backButton");
        forward = navigation->forward();
        forward->setName("forwardButton");
        pathBar = addChild<PathBar>();
        viewMode = addChild<ViewModeButtons>();
        detailsPlate = addChild<ui::HeaderButtonGroup>();
        details = detailsPlate->addButton("filemanager-details-pane", 24);
        details->setName("detailsPaneButton");
        details->setToolTip(tr("Details Pane"));
        details->onClicked = [] {
            auto& preferences = Preferences::instance();
            preferences.setShowDetailsPane(!preferences.showDetailsPane());
        };
        searchPlate = addChild<ui::HeaderButtonGroup>();
        search = searchPlate->addButton("search");
        search->setName("searchButton");
        title = addChild<ui::Label>();
        title->setName("windowTitle");
        title->setWeight(700);
        title->setElide(ui::Label::Elide::Middle);
        title->setVisible(false);
    }

    void setTitleOnly(bool titleOnly)
    {
        m_titleOnly = titleOnly;
        navigation->setVisible(!titleOnly);
        pathBar->setVisible(!titleOnly);
        viewMode->setVisible(!titleOnly);
        detailsPlate->setVisible(!titleOnly);
        searchPlate->setVisible(!titleOnly);
        title->setVisible(titleOnly);
        requestLayout();
    }

    ui::NavigationButtons* navigation;
    ui::HeaderButton* back;
    ui::HeaderButton* forward;
    PathBar* pathBar;
    ViewModeButtons* viewMode;
    ui::HeaderButtonGroup* detailsPlate;
    ui::HeaderButton* details;
    ui::HeaderButtonGroup* searchPlate;
    ui::HeaderButton* search;
    ui::Label* title;
    double sidebarWidth = SideBar::kDefaultWidth;

protected:
    void layout() override
    {
        if (m_titleOnly) {
            layoutTitle();
            return;
        }
        double x = sidebarWidth + kNavigationStart;
        const double right = geometry().width;
        // The plate is centred on the window controls' line.
        const ui::SizeF plate = navigation->sizeHint();
        navigation->setGeometry({x, kButtonsTopMargin + (kButtonSize - plate.height) / 2, plate.width,
                                 plate.height});
        x += plate.width + ui::window_controls::kSpacing;
        // The end margin lines the search glyph up with the tab bar's "+" below.
        const double end = right - kHeaderEndMargin;
        const ui::SizeF searchPlateSize = searchPlate->sizeHint();
        const double searchX = end - (kButtonSize + searchPlateSize.width) / 2;
        searchPlate->setGeometry({searchX, kButtonsTopMargin + (kButtonSize - searchPlateSize.height) / 2,
                                  searchPlateSize.width, searchPlateSize.height});
        const ui::SizeF viewModeSize = viewMode->sizeHint();
        const double viewModeX = searchX - ui::window_controls::kSpacing - viewModeSize.width;
        viewMode->setGeometry({viewModeX, kButtonsTopMargin + (kButtonSize - viewModeSize.height) / 2,
                               viewModeSize.width, viewModeSize.height});
        const ui::SizeF detailsSize = detailsPlate->sizeHint();
        const double detailsX = viewModeX - ui::window_controls::kSpacing - detailsSize.width;
        detailsPlate->setGeometry({detailsX, kButtonsTopMargin + (kButtonSize - detailsSize.height) / 2,
                                   detailsSize.width, detailsSize.height});
        const double pathEnd = detailsX - ui::window_controls::kSpacing;
        pathBar->setGeometry({x, kButtonsTopMargin, std::max(0.0, pathEnd - x), kButtonSize});
    }

private:
    // Centred on the window, clear of the controls by as much at the end as
    // they take at the start; the capitals centred on the controls' line.
    void layoutTitle()
    {
        const double width = geometry().width;
        const double height = geometry().height;
        const double scale = window() ? window()->scale() : 1;
        const double inset = m_header->leadingInset() + kSmallSpacing;
        const double available = std::max(0.0, width - 2 * inset);
        const ui::SizeF hint = title->sizeHint();
        const double textWidth = std::min(available, std::ceil(hint.width));
        title->setColor(ui::ColorId::Text);
        const double x = std::round(centeredStart(width, textWidth) * scale) / scale;
        const double y = std::round((height / 2 - title->capCenter()) * scale) / scale;
        title->setGeometry({x, y, textWidth, hint.height});
    }

    ui::WindowHeader* m_header;
    bool m_titleOnly = false;
};

// Fill the section of the shared toolbar that extends over the details
// pane. Without it the title bar exposed the translucent window background.
class DetailsHeaderBackdrop : public ui::View
{
protected:
    void paint(ui::Painter& painter) override
    {
        painter.fillRect(localRect(), ui::Theme::current().secondBackground);
    }
};

// The right-hand counterpart of SidebarDivider: dragging left makes the
// pane wider. The window supplies the available width to keep the file view usable.
class DetailsDivider : public ui::View
{
public:
    static constexpr double kWidth = 9;
    DetailsDivider() { setTouchBehavior(ui::TouchBehavior::Drag); }
    double paneWidth = Preferences::kDefaultDetailsPaneWidth;
    double maximumWidth = 420;
    std::function<void(double)> onResized;
    std::function<void(std::optional<double>)> onFinished;
    bool acceptsPointer() const override { return true; }
    ui::CursorShape cursorShape() const override { return ui::CursorShape::ResizeHorizontal; }

protected:
    void paint(ui::Painter& painter) override
    {
        const double height = geometry().height;
        if (height < 64)
            return;
        painter.fillRoundedRect({(kWidth - 3) / 2, (height - 30) / 2, 3, 30}, 1.5,
                                ui::Theme::current().disabledText.withAlpha(0.32));
    }

    void pointerPress(const ui::PointerEvent& event) override
    {
        if (event.button != ui::MouseButton::Left)
            return;
        if (event.clickCount == 2) {
            m_dragging = false;
            onFinished(Preferences::kDefaultDetailsPaneWidth);
            return;
        }
        m_dragging = true;
        m_startWidth = paneWidth;
        m_startX = mapToWindow(event.position).x;
    }

    void pointerMove(const ui::PointerEvent& event) override
    {
        if (m_dragging)
            onResized(widthAt(event));
    }

    void pointerRelease(const ui::PointerEvent& event) override
    {
        if (!m_dragging)
            return;
        m_dragging = false;
        const double width = widthAt(event);
        onFinished(width == m_startWidth ? std::nullopt : std::optional{width});
    }

private:
    double widthAt(const ui::PointerEvent& event) const
    {
        const double delta = std::round(m_startX - mapToWindow(event.position).x);
        if (delta == 0)
            return m_startWidth;
        return std::clamp(std::round(m_startWidth + delta), 180.0, maximumWidth);
    }
    bool m_dragging = false;
    double m_startWidth = Preferences::kDefaultDetailsPaneWidth;
    double m_startX = 0;
};

class FolderWindowRoot : public ui::View
{
public:
    FolderWindowRoot(FolderWindow* window, bool standalone)
        : standalone(standalone)
        , m_window(window)
    {
        sidebar = addChild<SideBar>(FolderWindow::kHeaderInset);
        pages = addChild<ui::View>();
        pages->setName("pages");
        detailsHeader = addChild<DetailsHeaderBackdrop>();
        detailsHeader->setName("detailsHeaderBackdrop");
        detailsHeader->setVisible(false);
        detailsPane = addChild<DetailsPane>();
        detailsPane->setVisible(false);
        tabBar = addChild<ui::WindowTabBar>();
        tabBar->setName("folderTabBar");
        tabBar->setTabWidthRange(140, 0);
        tabBar->setTrackInsets({kSmallSpacing, 4, kNewTabStartGap + kNewTabButtonSize + kNewTabEndMargin, 4});
        tabBar->setPressedFeedback(true);
        newTab = addChild<ui::HeaderButton>("add", kNewTabButtonSize);
        newTab->setName("newTab");
        newTab->setPlateAlphas({0.05, 0.10}, {0.05, 0.10});
        scopeBar = addChild<SearchScopeBar>();
        trashBar = addChild<TrashBar>();
        header = addChild<ui::WindowHeader>(FolderWindow::kHeaderInset);
        row = header->setContent<HeaderRow>(header);
        header->setContentUnderButtons(true);
        row->setTitleOnly(standalone);
        divider = addChild<ui::SidebarDivider>(SideBar::kMinimumWidth, SideBar::kMaximumWidth,
                                               SideBar::kDefaultWidth);
        divider->setName("sidebarDivider");
        detailsDivider = addChild<DetailsDivider>();
        detailsDivider->setName("detailsDivider");
        detailsDivider->setVisible(false);
        detailsWidth = Preferences::instance().detailsPaneWidth();
        detailsDivider->onResized = [this](double width) {
            previewWidth = width;
            requestLayout();
        };
        detailsDivider->onFinished = [this](std::optional<double> width) {
            previewWidth.reset();
            if (width) {
                detailsWidth = *width;
                Preferences::instance().setDetailsPaneWidth(*width);
            }
            requestLayout();
        };
        sidebar->setVisible(!standalone);
        divider->setVisible(!standalone);
        sidebarWidth = std::clamp(Preferences::instance().sidebarWidth(), SideBar::kMinimumWidth,
                                  SideBar::kMaximumWidth);
        divider->onResized = [this](double width) {
            sidebarWidth = width;
            requestLayout();
        };
        divider->onFinished = [this](double width) {
            sidebarWidth = width;
            requestLayout();
            Preferences::instance().setSidebarWidth(width);
        };
    }

    // A disk image's window: the pages and the header, no sidebar.
    const bool standalone;
    SideBar* sidebar;
    ui::SidebarDivider* divider;
    double sidebarWidth;
    ui::View* pages;
    DetailsHeaderBackdrop* detailsHeader;
    DetailsPane* detailsPane;
    DetailsDivider* detailsDivider;
    double detailsWidth = Preferences::kDefaultDetailsPaneWidth;
    std::optional<double> previewWidth;
    ui::WindowTabBar* tabBar;
    ui::HeaderButton* newTab;
    SearchScopeBar* scopeBar;
    TrashBar* trashBar;
    ui::WindowHeader* header;
    HeaderRow* row;
    bool tabsShown = false;
    bool scopeShown = false;
    bool trashShown = false;

    double barsHeight() const
    {
        return FolderWindow::kHeaderInset + (tabsShown ? FolderWindow::kTabBarHeight : 0) + (scopeShown ? kBarHeight : 0)
                + (trashShown ? kBarHeight : 0);
    }

protected:
    void layout() override
    {
        const double width = geometry().width;
        const double height = geometry().height;
        // The folder view keeps the width it has at the window's minimum size.
        const bool detailsShown = detailsPane->isVisible();
        // Keep room for the file view even at the window's minimum size.
        const double minimumContent = detailsShown ? 240 : kMinimumContentWidth;
        const double minimumPane = detailsShown ? 180 : 0;
        const double widest = std::max(SideBar::kMinimumWidth,
                                       std::min(SideBar::kMaximumWidth, width - minimumContent - minimumPane));
        const double left = standalone ? 0 : std::min(sidebarWidth, widest);
        const double maxPane = std::max(180.0, std::min(420.0, width - left - minimumContent));
        const double paneWidth = detailsShown ? std::clamp(previewWidth.value_or(detailsWidth), 180.0, maxPane) : 0;
        sidebar->setGeometry({0, 0, left, height});
        row->sidebarWidth = left;
        row->requestLayout();
        divider->setSidebarWidth(left);
        divider->setGeometry({left - ui::SidebarDivider::kWidth / 2, 0, ui::SidebarDivider::kWidth, height});
        const ui::RectF content {left, 0, std::max(0.0, width - left), height};
        const double fileWidth = std::max(0.0, content.width - paneWidth);
        pages->setGeometry({left, 0, fileWidth, height});
        for (const auto& page : pages->children())
            page->setGeometry({0, 0, fileWidth, height});
        const double paneTop = barsHeight();
        detailsHeader->setVisible(detailsShown);
        detailsHeader->setGeometry({left + fileWidth, 0, paneWidth, paneTop});
        detailsPane->setGeometry({left + fileWidth, paneTop, paneWidth, std::max(0.0, height - paneTop)});
        detailsDivider->setVisible(detailsShown);
        detailsDivider->paneWidth = paneWidth;
        detailsDivider->maximumWidth = maxPane;
        detailsDivider->setGeometry({left + fileWidth - DetailsDivider::kWidth / 2, paneTop,
                                     DetailsDivider::kWidth, std::max(0.0, height - paneTop)});

        double y = FolderWindow::kHeaderInset;
        const double tabBarHeight = tabsShown ? FolderWindow::kTabBarHeight : 0;
        tabBar->setVisible(tabsShown);
        tabBar->setGeometry({left, y, content.width, tabBarHeight});
        newTab->setVisible(tabsShown);
        newTab->setGeometry({left + content.width - kNewTabEndMargin - kNewTabButtonSize,
                             y + centeredStart(tabBarHeight, kNewTabButtonSize), kNewTabButtonSize,
                             kNewTabButtonSize});
        y += tabBarHeight;
        scopeBar->setVisible(scopeShown);
        scopeBar->setGeometry({left, y, content.width, scopeShown ? kBarHeight : 0});
        y += scopeShown ? kBarHeight : 0;
        trashBar->setVisible(trashShown);
        trashBar->setGeometry({left, y, content.width, trashShown ? kBarHeight : 0});

        header->setGeometry({0, 0, width, FolderWindow::kHeaderInset});
        m_window->updateBlur();
    }

    // Takes a tab pulled out of a window of this process over the header or
    // the tabs; while it is there the tab bar shows it where it would drop.
    bool canDrop(const ui::DropOffer& offer) const override
    {
        return !standalone && sourceOf(offer) != nullptr;
    }

    void dragEnter(const ui::DragEvent& event) override
    {
        dragUpdate(event);
    }

    uint32_t dragUpdate(const ui::DragEvent& event) override
    {
        const double bottom = FolderWindow::kHeaderInset + (tabsShown ? FolderWindow::kTabBarHeight : 0);
        const bool over = event.position.y < bottom;
        const double x = event.position.x - tabBar->geometry().x;
        if (over && !m_window->m_incoming) {
            FolderWindow* source = sourceOf(*event.offer);
            FolderPage* page = source ? source->currentPage() : nullptr;
            m_window->setIncoming(true);
            tabBar->beginIncoming(page ? page->tabTitle() : std::string(), x);
        } else if (over) {
            tabBar->setIncomingX(x);
        } else if (m_window->m_incoming) {
            dragLeave();
        }
        return over ? ui::MoveAction : ui::NoAction;
    }

    void dragLeave() override
    {
        if (!m_window->m_incoming)
            return;
        tabBar->endIncoming(false);
        m_window->setIncoming(false);
    }

    uint32_t drop(const ui::DragEvent& event) override
    {
        FolderWindow* source = sourceOf(*event.offer);
        if (!source || !m_window->m_incoming) {
            dragLeave();
            return ui::NoAction;
        }
        const int index = tabBar->incomingIndex();
        tabBar->endIncoming(true);
        m_window->m_incoming = false;
        m_window->adoptTab(source, index);
        return ui::MoveAction;
    }

private:
    FolderWindow* sourceOf(const ui::DropOffer& offer) const
    {
        const ui::DragSource* source = offer.localSource();
        if (!source || !offer.hasMimeType(kTabMimeType) || source->context == m_window)
            return nullptr;
        return static_cast<FolderWindow*>(const_cast<void*>(source->context));
    }

    FolderWindow* m_window;
};

FolderWindow::FolderWindow(FileManagerHost* host, const FolderPage::Start& start, ui::SizeF size, Kind kind)
    : m_host(host)
    , m_kind(kind)
    , m_window(std::make_unique<ui::Window>())
{
    m_window->setTitle(tr("Files"));
    if (m_kind == Kind::DiskImage) {
        // At the size the image was made for when it says, never smaller,
        // so no stored place falls outside.
        const ui::SizeF content = start.arrangement ? start.arrangement->contentSize() : ui::SizeF {};
        if (content.width > 0 && content.height > 0) {
            m_fitted = true;
            m_window->setMinimumSize(fittedSize(content));
            m_window->resize(fittedSize(content));
        } else {
            m_window->setMinimumSize(kMinimumDiskImageSize);
            m_window->resize(fittedSize(kDiskImageContentSize));
        }
    } else {
        m_window->setMinimumSize({kMinimumWidth, 500});
        if (size.width > 0 && size.height > 0) {
            m_window->resize(size);
        } else {
            m_window->resize({828, 500});
            m_window->setRestoresSize("main");
        }
    }

    auto root = std::make_unique<FolderWindowRoot>(this, m_kind == Kind::DiskImage);
    m_root = root.get();
    m_window->setContentView(std::move(root));
    // The platform's zoom fits such a window to its content, which it is already.
    if (m_fitted)
        m_root->header->setMaximizeEnabled(false);
    m_sidebar = m_root->sidebar;
    m_sidebar->setTitle(tr("Files"));
    m_pathBar = m_root->row->pathBar;
    m_tabBar = m_root->tabBar;
    m_back = m_root->row->back;
    m_forward = m_root->row->forward;
    m_toast = std::make_unique<ui::Toast>(m_window.get());

    m_back->onClicked = [this] {
        if (FolderPage* page = currentPage())
            page->goBack();
    };
    m_forward->onClicked = [this] {
        if (FolderPage* page = currentPage())
            page->goForward();
    };
    m_root->row->search->onClicked = [this] { m_pathBar->openSearch(); };

    m_pathBar->onItemClicked = [this](const std::string& path) {
        if (FolderPage* page = currentPage())
            page->openUrl(path);
    };
    m_pathBar->onEditorAccepted = [this](const std::string& path) {
        if (FolderPage* page = currentPage())
            page->openUrl(path);
    };
    m_pathBar->onOpenInNewTab = [this](const std::string& path) { openTab(path); };
    m_pathBar->onOpenInNewWindow = [this](const std::string& path) {
        if (FolderPage* page = currentPage())
            page->model().openInNewWindow(path);
    };
    m_pathBar->onFinished = [this] {
        if (FolderPage* page = currentPage())
            page->focusView();
    };

    m_sidebar->onClicked = [this](const std::string& path) {
        if (FolderPage* page = currentPage())
            page->openUrl(path);
    };
    m_sidebar->onOpenInNewTab = [this](const std::string& path) { openTab(path); };
    m_sidebar->onOpenInNewWindow = [this](const std::string& path) {
        if (FolderPage* page = currentPage())
            page->model().openInNewWindow(path);
    };

    m_root->newTab->onClicked = [this] {
        if (FolderPage* page = currentPage())
            openTab(page->currentUrl());
    };
    m_tabBar->onCurrentChanged = [this](int index) { setCurrentTab(index); };
    m_tabBar->onCloseRequested = [this](int index) { closeTab(index); };
    m_tabBar->onMoveRequested = [this](int from, int to) { moveTab(from, to); };
    m_tabBar->onContextMenuRequested = [this](int index, ui::PointF position) { showTabMenu(index, position); };
    m_tabBar->onDetachRequested = [this](int index, ui::PointF position) {
        // Later, not from inside the tab bar's own handler: taking the tab out
        // changes the tabs it is running over.
        base::EventLoop::current()->post([this, alive = m_alive, index, position] {
            if (*alive)
                detachTab(index, position);
        });
    };

    m_window->onActiveChanged = [this] {
        updateBackground();
        if (m_window->isActive()) {
            applyFittedSize();
            if (FolderPage* page = currentPage())
                page->activatePreview();
        }
    };
    m_window->onStatesChanged = [this] { updateBackground(); };
    m_window->onCloseRequested = [this] { close(); };
    m_subscriptions.push_back(Preferences::instance().changed.connect([this] { updateHeader(); }));
    m_subscriptions.push_back(ui::Application::instance()->languageChanged.connect([this] { retranslate(); }));

    m_subscriptions.push_back(OperationsClient::instance().trashEmptied.connect([this] {
        for (int i = tabCount() - 1; i >= 0; --i) {
            if (m_tabs[size_t(i)].page->model().isTrash())
                closeTab(i);
        }
    }));
    m_subscriptions.push_back(m_sidebar->places().changed.connect([this] { updateMounts(); }));
    updateMounts();

    addShortcuts();
    buildMainMenu();
    openTabSelecting(start);
    updateTitle();
    updateBackground();
}

FolderWindow::~FolderWindow()
{
    *m_alive = false;
}

FolderPage* FolderWindow::currentPage() const
{
    return m_tabs.empty() ? nullptr : m_tabs[size_t(std::clamp(m_currentTab, 0, int(m_tabs.size()) - 1))].page;
}

// Every tab keeps its folder, history, view, selection, scroll position and
// search, and an open rename or path editor its text.
void FolderWindow::retranslate()
{
    updateTitle();
    m_sidebar->setTitle(tr("Files"));
    m_sidebar->retranslate();
    m_pathBar->retranslate();
    m_root->row->viewMode->retranslate();
    m_root->row->details->setToolTip(tr("Details Pane"));
    m_root->scopeBar->retranslate();
    m_root->trashBar->retranslate();
    for (const Tab& tab : m_tabs)
        tab.page->retranslate();
    if (m_detachedTab)
        m_detachedTab->page->retranslate();
    if (FolderPage* page = currentPage())
        m_pathBar->updateUrl(page->currentUrl());
    if (m_archivePassword)
        m_archivePassword->retranslate();
    if (m_aboutDialog) {
        m_aboutDialog.reset();
        showAbout();
    }
    buildMainMenu();
    updateTabBar();
    updateHeader();
}

void FolderWindow::updateTitle()
{
    FolderPage* page = currentPage();
    if (m_kind != Kind::DiskImage || !page) {
        m_window->setTitle(tr("Files"));
        return;
    }
    const std::string name = page->folderName();
    m_window->setTitle(name);
    if (m_root->row->title->text() != name) {
        m_root->row->title->setText(name);
        m_root->row->requestLayout();
    }
}

void FolderWindow::show()
{
    m_window->show();
}

void FolderWindow::close()
{
    // The window goes on the next turn, not from inside its own handlers.
    m_closed = true;
    m_window->hide();
    base::EventLoop::current()->post([this, alive = m_alive] {
        if (*alive)
            m_host->windowClosed(this);
    });
}

void FolderWindow::addShortcuts()
{
    ui::Window& window = *m_window;
    window.addShortcut(ui::ControlModifier, 'w', [this] { closeTab(m_currentTab); });
    window.addShortcut(ui::ControlModifier, 'k', [this] { m_sidebar->connectToServer(); });
    // A disk image's window has no tabs and no search field.
    if (m_kind == Kind::DiskImage)
        return;
    window.addShortcut(ui::ControlModifier, 't', [this] {
        if (FolderPage* page = currentPage())
            openTab(page->currentUrl());
    });
    window.addShortcut(ui::ControlModifier, ui::key::Tab, [this] {
        setCurrentTab((m_currentTab + 1) % std::max(1, tabCount()));
    });
    window.addShortcut(ui::ControlModifier | ui::ShiftModifier, ui::key::Tab, [this] {
        setCurrentTab((m_currentTab + tabCount() - 1) % std::max(1, tabCount()));
    });
    window.addShortcut(ui::ControlModifier, 'f', [this] { m_pathBar->openSearch(); });
    window.addShortcut(ui::AltModifier, 'p', [] {
        auto& preferences = Preferences::instance();
        preferences.setShowDetailsPane(!preferences.showDetailsPane());
    });
}

static bool onVolume(const std::string& path, const std::string& root)
{
    return path == root || path.starts_with(root + '/');
}

void FolderWindow::updateMounts()
{
    const PlacesModel& places = m_sidebar->places();
    std::set<std::string> mounts;
    for (int i = 0; i < places.count(); ++i) {
        const auto& place = places.at(i);
        if (place.isDevice() && place.accessible && place.path() != "/")
            mounts.insert(place.path());
    }

    for (const std::string& root : m_mounts) {
        if (mounts.contains(root))
            continue;
        for (int i = tabCount() - 1; i >= 0; --i) {
            if (onVolume(m_tabs[size_t(i)].page->currentUrl(), root))
                closeTab(i);
        }
    }
    m_mounts = std::move(mounts);
}

void FolderWindow::recoverFolder(FolderPage* page)
{
    std::string path = page->currentUrl();
    std::string removed;
    std::error_code error;
    while (path != "/" && !std::filesystem::is_directory(path, error)) {
        // The filesystem can disappear before the sidebar reports the unmount.
        if (m_mounts.contains(path))
            return;
        removed = path;
        path = parentPath(path);
    }
    if (!removed.empty())
        page->model().recoverFolder(path, removed);
}

void FolderWindow::openTab(const std::string& url)
{
    openTabSelecting({url, {}, {}, {}});
}

void FolderWindow::openTabSelecting(const FolderPage::Start& start, int index)
{
    auto page = std::make_unique<FolderPage>(this, start);
    FolderPage* raw = page.get();
    m_root->pages->addChild(std::move(page));
    if (m_kind == Kind::DiskImage)
        raw->model().setOpensFoldersInWindows(true);

    Tab tab {raw, {}};
    tab.subscriptions.push_back(raw->folderRemoved.connect([this, raw] { recoverFolder(raw); }));
    tab.subscriptions.push_back(raw->currentUrlChanged.connect([this, raw] {
        if (currentPage() == raw)
            syncNavigation();
        updateTabBar();
        if (m_kind == Kind::DiskImage)
            updateTitle();
    }));
    tab.subscriptions.push_back(raw->model().historyChanged.connect([this, raw] {
        if (currentPage() == raw)
            updateHeader();
    }));
    tab.subscriptions.push_back(raw->model().notification.connect([this](const std::string& message) {
        notify(message);
    }));
    const auto selectionUpdated = [this, raw] {
        if (currentPage() == raw)
            updateDetailsPane();
    };
    tab.subscriptions.push_back(raw->model().selectionChanged.connect(selectionUpdated));
    tab.subscriptions.push_back(raw->model().statusChanged.connect(selectionUpdated));
    tab.subscriptions.push_back(raw->model().listingCompleted.connect(selectionUpdated));
    tab.subscriptions.push_back(raw->model().rowsChanged.connect([selectionUpdated](const ContentsChange&) {
        selectionUpdated();
    }));
    tab.subscriptions.push_back(raw->model().rowDataChanged.connect([selectionUpdated](int) {
        selectionUpdated();
    }));
    tab.subscriptions.push_back(raw->model().countChanged.connect([this, raw] {
        if (currentPage() == raw)
            m_root->trashBar->requestLayout();
    }));
    tab.subscriptions.push_back(raw->model().searchChanged.connect([this, raw] {
        if (currentPage() == raw)
            updateHeader();
        updateTabBar();
    }));
    tab.subscriptions.push_back(raw->arrangementChanged.connect([this, raw] {
        fitToArrangement(raw);
        if (currentPage() == raw)
            updateHeader();
    }));
    raw->onOpenInNewTab = [this](const std::string& url) {
        if (m_kind == Kind::DiskImage)
            openFolders({url});
        else
            openTab(url);
    };
    raw->onCloseRequested = [this] { closeTab(m_currentTab); };
    raw->onRequestPathEditor = [this] {
        if (m_kind != Kind::DiskImage)
            m_pathBar->openEditor();
    };
    raw->onContextMenu = [this](ui::PointF position) { showContextMenu(position); };

    insertTab(std::move(tab), index < 0 || index > int(m_tabs.size()) ? int(m_tabs.size()) : index);
}

void FolderWindow::fitToArrangement(FolderPage* page)
{
    // A disk image's window opens at the size it was made for: only the
    // window's first folder, once.
    const ArrangedFolder* arranged = page->arrangement();
    if (m_fitted || !arranged || tabCount() != 1 || page->model().canGoBack())
        return;
    const ui::SizeF content = arranged->contentSize();
    if (content.width <= 0 || content.height <= 0)
        return;
    m_fitted = true;
    m_fittedSize = fittedSize(content);
    if (m_kind == Kind::DiskImage)
        m_root->header->setMaximizeEnabled(false);
    // The configure that activates a new window still carries the size it
    // opened at, and would undo one asked for before it.
    if (m_window->isActive())
        applyFittedSize();
}

ui::SizeF FolderWindow::fittedSize(ui::SizeF content) const
{
    if (m_kind == Kind::DiskImage)
        return {content.width, content.height + kHeaderInset};
    return {std::max(kMinimumWidth, content.width + m_root->sidebarWidth), content.height + headerHeight()};
}

void FolderWindow::applyFittedSize()
{
    if (m_fittedSize.width <= 0)
        return;
    if (m_kind == Kind::DiskImage)
        m_window->setMinimumSize(m_fittedSize);
    else
        m_window->setMinimumSize({kMinimumWidth, std::min(500.0, m_fittedSize.height)});
    m_window->resize(m_fittedSize);
    m_fittedSize = {};
}

void FolderWindow::insertTab(Tab tab, int index)
{
    const int at = std::clamp(index, 0, int(m_tabs.size()));
    const std::string title = tab.page->tabTitle();
    m_tabs.insert(m_tabs.begin() + at, std::move(tab));
    m_tabBar->insertTab(at, title);
    m_currentTab = at;
    syncNavigation();
}

// Opens the tab in a window of its own, which follows the pointer until it is
// dropped; Escape puts the tab back. `position` is the pointer in this window.
void FolderWindow::detachTab(int index, ui::PointF position)
{
    if (index < 0 || index >= tabCount() || tabCount() < 2 || m_detachedTab) {
        m_tabBar->cancelDetach();
        return;
    }

    m_detaching = true;
    m_detachedIndex = index;
    m_detachedTab = std::move(m_tabs[size_t(index)]);
    m_tabs.erase(m_tabs.begin() + index);
    m_tabBar->removeTab(index);
    m_currentTab = std::max(0, m_currentTab - (index <= m_currentTab ? 1 : 0));
    FolderPage* page = m_detachedTab->page;
    page->setVisible(false);
    syncNavigation();

    const FolderModel::TabState state = page->model().tabState();
    FolderWindow* detached = m_host->openFolderWindow({page->currentUrl(), state.selection, state.back, state.forward},
                                                      m_window.get());
    const auto putBack = [this] {
        Tab tab = std::move(*m_detachedTab);
        m_detachedTab.reset();
        m_detachedWindow = nullptr;
        m_detaching = false;
        insertTab(std::move(tab), m_detachedIndex);
    };
    if (!detached) {
        putBack();
        return;
    }
    m_detachedWindow = detached;

    // The pointer stays over the new window's header, as far across as it
    // is over this one.
    ui::DragSource source;
    source.mimeTypes = {kTabMimeType};
    source.data = [](const std::string&) { return std::string(); };
    source.actions = ui::MoveAction;
    source.attachedWindow = &detached->window();
    source.attachedOffset = {std::min(position.x, detached->window().size().width - 1), kHeaderInset / 2};
    source.context = detached;

    // Escape puts the tab back; let go anywhere, it stays in its window.
    source.onEnded = [this, alive = m_alive, detached, detachedAlive = detached->m_alive,
                      putBack](ui::DropAction, bool dropped) {
        if (!*alive)
            return;
        m_detaching = false;
        const bool open = *detachedAlive && !detached->m_closed;
        if (m_detachedTab && !dropped && open) {
            detached->close();
            putBack();
            return;
        }
        if (m_detachedTab) {
            std::shared_ptr<ui::View> gone = m_root->pages->takeChild(m_detachedTab->page);
            base::EventLoop::current()->post([gone] {});
            m_detachedTab.reset();
        }
        m_detachedWindow = nullptr;
        updateHeader();
        if (open)
            detached->window().activate();
    };

    if (!m_tabBar->startDrag(std::move(source))) {
        detached->close();
        putBack();
        return;
    }
    updateHeader();
}

// Takes the tab of a window pulled out of another, which closes; the window
// it came from gets its own tab back as it was.
void FolderWindow::adoptTab(FolderWindow* source, int index)
{
    if (index < 0)
        index = tabCount();
    if (m_detachedTab && m_detachedWindow == source) {
        Tab tab = std::move(*m_detachedTab);
        m_detachedTab.reset();
        m_detachedWindow = nullptr;
        insertTab(std::move(tab), index);
    } else if (FolderPage* page = source->currentPage()) {
        const FolderModel::TabState state = page->model().tabState();
        openTabSelecting({page->currentUrl(), state.selection, state.back, state.forward}, index);
    }
    source->close();
    updateHeader();
    m_window->activate();
}

void FolderWindow::setIncoming(bool incoming)
{
    m_incoming = incoming;
    updateHeader();
}

void FolderWindow::showTabMenu(int index, ui::PointF position)
{
    if (index < 0 || index >= tabCount())
        return;
    m_menu = std::make_unique<ui::Menu>();
    m_menu->addItem(tr("Open In New Tab"), [this, index] {
        if (index < tabCount())
            openTab(m_tabs[size_t(index)].page->currentUrl());
    });
    m_menu->addItem(tr("Close Tab"), [this, index] { closeTab(index); });
    m_menu->popup(m_window.get(), position);
}

void FolderWindow::closeTab(int index)
{
    if (index < 0 || index >= int(m_tabs.size()))
        return;
    if (m_tabs.size() == 1) {
        close();
        return;
    }
    FolderPage* page = m_tabs[size_t(index)].page;
    m_tabs.erase(m_tabs.begin() + index);
    m_tabBar->removeTab(index);
    m_currentTab = std::max(0, m_currentTab - (index <= m_currentTab ? 1 : 0));
    std::shared_ptr<ui::View> gone = m_root->pages->takeChild(page);
    base::EventLoop::current()->post([gone] {});
    syncNavigation();
}

void FolderWindow::setCurrentTab(int index)
{
    if (index < 0 || index >= int(m_tabs.size()) || index == m_currentTab)
        return;
    m_currentTab = index;
    syncNavigation();
    if (FolderPage* page = currentPage())
        page->activatePreview();
}

void FolderWindow::moveTab(int from, int to)
{
    const int count = int(m_tabs.size());
    if (from == to || from < 0 || to < 0 || from >= count || to >= count)
        return;
    FolderPage* active = currentPage();
    Tab tab = std::move(m_tabs[size_t(from)]);
    m_tabs.erase(m_tabs.begin() + from);
    m_tabs.insert(m_tabs.begin() + to, std::move(tab));
    m_tabBar->moveTab(from, to);
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].page == active)
            m_currentTab = int(i);
    }
    syncNavigation();
}

void FolderWindow::syncNavigation()
{
    FolderPage* page = currentPage();
    if (!page)
        return;
    for (const Tab& tab : m_tabs)
        tab.page->setVisible(tab.page == page);
    m_pathBar->setFolderModel(&page->model());
    if (!m_archivePassword)
        m_archivePassword = std::make_unique<ArchivePasswordPrompt>();
    m_archivePassword->setModel(&page->model(), m_window.get());
    m_pathBar->closeEditor();
    m_sidebar->updateSelection(page->currentUrl());
    m_pathBar->updateUrl(page->currentUrl());
    updateTabBar();
    updateHeader();
    page->focusView();
}

void FolderWindow::updateTabBar()
{
    for (int i = 0; i < tabCount() && i < m_tabBar->count(); ++i) {
        const std::string title = m_tabs[size_t(i)].page->tabTitle();
        if (m_tabBar->tabTitle(i) != title)
            m_tabBar->setTabTitle(i, title);
    }
    if (m_tabBar->currentIndex() != m_currentTab)
        m_tabBar->setCurrentIndex(m_currentTab);
}

double FolderWindow::headerHeight() const
{
    return m_root->barsHeight();
}

void FolderWindow::updateHeader()
{
    FolderPage* page = currentPage();
    if (!page)
        return;
    FolderModel& model = page->model();
    m_back->setEnabled(model.canGoBack());
    m_forward->setEnabled(model.canGoForward());
    m_root->row->viewMode->updateMode(page->arrangement() != nullptr);

    // A tab being dragged out or in keeps the bar up even with one tab, so
    // it can be dragged back.
    m_root->tabsShown = m_tabs.size() > 1 || m_incoming || m_detaching;
    m_root->scopeShown = !model.searchText().empty();
    m_root->trashShown = model.isTrash() && model.searchText().empty();
    m_root->scopeBar->setModel(&model, page->folderName());
    m_root->trashBar->setModel(&model);
    const double height = headerHeight();
    for (const Tab& tab : m_tabs)
        tab.page->setHeaderHeight(height);
    updateDetailsPane();
    m_root->requestLayout();
}

void FolderWindow::updateDetailsPane()
{
    const bool show = m_kind == Kind::Browser && Preferences::instance().showDetailsPane();
    m_root->row->details->setChecked(show);
    if (!show && !m_root->detailsPane->isVisible())
        return;
    m_root->detailsPane->setVisible(show);
    FolderPage* page = currentPage();
    m_root->detailsPane->updateSelection(show && page ? &page->model() : nullptr);
}

void FolderWindow::updateBackground()
{
    const bool active = m_window->isActive();
    m_window->setBackgroundColor(active ? ui::ColorId::TranslucentWindowBackground
                                        : ui::ColorId::TranslucentWindowBackgroundInactive);
    updateBlur();
    // Views colour their text by it as they lay out.
    m_window->requestLayout();
}

void FolderWindow::updateBlur()
{
    const ui::SizeF size = m_window->size();
    const double left = m_root->standalone
            ? 0
            : (m_root->sidebar->geometry().width > 0 ? m_root->sidebar->geometry().width : m_root->sidebarWidth);
    if (left <= 0 || size.width <= 0 || size.height <= 0) {
        m_window->setBackgroundBlur({}, 0);
        return;
    }
    const double radius = ui::Theme::current().windowRadius;
    // Extend past the sidebar divider by the corner radius so the opaque
    // content pane hides the right rounded corners cleanly.
    m_window->setBackgroundBlur({0, 0, std::min(size.width, left + radius), size.height}, radius);
}

void FolderWindow::showContextMenu(ui::PointF position)
{
    FolderPage* page = currentPage();
    if (!page)
        return;
    m_menu = createFolderMenu(page->model());
    m_menu->popup(m_window.get(), position);
}

void FolderWindow::showAbout()
{
    if (m_aboutDialog) {
        m_aboutDialog->show();
        return;
    }

    m_aboutDialog = std::make_unique<ui::AboutDialog>(m_window.get());
    m_aboutDialog->setName(tr("Files"));
    m_aboutDialog->setDescription(tr("Browses and organizes your files."));
    m_aboutDialog->setIconSource("system-file-manager");
    m_aboutDialog->onClosed = [this] {
        std::shared_ptr<ui::AboutDialog> doomed(std::move(m_aboutDialog));
        base::EventLoop::current()->post([doomed] {});
    };
    m_aboutDialog->show();
}

void FolderWindow::buildMainMenu()
{
    // Starts reading the shortcut convention, which some rows' keys follow.
    ui::commandKeys();
    m_window->setMainMenu(nullptr);
    m_mainMenu = std::make_unique<ui::Menu>();
    const uint32_t control = ui::ControlModifier;
    const uint32_t shift = ui::ShiftModifier;
    const uint32_t alt = ui::AltModifier;
    const auto onPage = [this](std::function<void(FolderPage&)> action) {
        return [this, action] {
            if (FolderPage* page = currentPage())
                action(*page);
        };
    };
    const auto onAction = [this](const std::string& name) {
        return [this, name] {
            if (FolderPage* page = currentPage())
                triggerAction(page->model(), name);
        };
    };
    // A row that shows and does what the folder's action of that name does.
    struct ActionRow
    {
        ui::Menu* menu;
        size_t index;
        std::string name;
    };
    auto actionRows = std::make_shared<std::vector<ActionRow>>();
    const auto addAction = [&](ui::Menu* menu, const std::string& name) {
        const size_t index = menu->addItem(name, onAction(name));
        actionRows->push_back({menu, index, name});
        return index;
    };
    const auto prepare = [this, actionRows] {
        FolderPage* page = currentPage();
        if (!page)
            return;
        FolderModel& model = page->model();
        model.prepareContextMenu();
        // Without a selection the folder's actions apply to the folder itself;
        // these act on selected items only.
        static const std::set<std::string> onSelection {"open", "openWith", "showInFolder", "rename",
                                                        "compress", "trash", "restore", "del"};
        for (const ActionRow& row : *actionRows) {
            const FolderModel::Action& action = model.action(row.name);
            row.menu->setItemText(row.index, action.text);
            row.menu->setItemVisible(row.index, action.visible);
            row.menu->setItemEnabled(row.index, action.enabled && (model.hasSelection() || !onSelection.count(row.name)));
        }
    };

    ui::Menu* application = m_mainMenu->addSubmenu(tr("Files"));
    application->setRole(ui::MenuRole::Application);
    application->addItem(tr("About Files"), [this] { showAbout(); });
    application->addSeparator();
    application->addItem(tr("Hide Files"), [this] { m_window->hideApplication(); });

    // A disk image's window has no tabs, path bar or search field.
    const bool browser = m_kind == Kind::Browser;
    ui::Menu* file = m_mainMenu->addSubmenu(tr("File"));
    file->addItem(tr("New Window"), onPage([](FolderPage& page) { page.model().openInNewWindow(page.currentUrl()); }));
    if (browser) {
        const size_t newTabRow = file->addItem(tr("New Tab"), onPage([this](FolderPage& page) { openTab(page.currentUrl()); }));
        file->setItemKeyEquivalent(newTabRow, "t", control);
    }
    addAction(file, "newFolder");
    addAction(file, "newTextFile");
    file->addSeparator();
    const size_t open = addAction(file, "open");
    file->setItemKeyEquivalent(open, "Return", 0);
    addAction(file, "openWith");
    addAction(file, "showInFolder");
    file->addSeparator();
    const size_t properties = addAction(file, "properties");
    const size_t rename = addAction(file, "rename");
    file->setItemKeyEquivalent(rename, "F2", 0);
    addAction(file, "compress");
    file->addSeparator();
    const size_t trash = addAction(file, "trash");
    addAction(file, "restore");
    const size_t deleteRow = addAction(file, "del");
    file->setItemKeyEquivalent(deleteRow, "Delete", 0);
    addAction(file, "emptyTrash");
    file->addSeparator();
    if (browser) {
        const size_t find = file->addItem(tr("Find"), [this] { m_pathBar->openSearch(); });
        file->setItemKeyEquivalent(find, "f", control);
        file->addSeparator();
    }
    const size_t closeRow = browser ? file->addItem(tr("Close Tab"), [this] { closeTab(m_currentTab); })
                                    : file->addItem(tr("Close Window"), [this] { close(); });
    file->setItemKeyEquivalent(closeRow, "w", control);
    file->onAboutToShow = [prepare, file, properties, trash] {
        prepare();
        // The folder's keys differ between the two shortcut conventions.
        if (ui::commandKeys()) {
            file->setItemKeyEquivalent(properties, "i", ui::ControlModifier);
            file->setItemKeyEquivalent(trash, "BackSpace", ui::ControlModifier);
        } else {
            file->setItemKeyEquivalent(properties, "Return", ui::AltModifier);
            file->setItemKeyEquivalent(trash, "Delete", 0);
        }
    };

    ui::Menu* edit = m_mainMenu->addSubmenu(tr("Edit"));
    const size_t undo = addAction(edit, "undo");
    edit->setItemKeyEquivalent(undo, "z", control);
    const size_t redo = addAction(edit, "redo");
    edit->setItemKeyEquivalent(redo, "z", control | shift);
    edit->addSeparator();
    const size_t cut = addAction(edit, "cut");
    edit->setItemKeyEquivalent(cut, "x", control);
    const size_t copy = addAction(edit, "copy");
    edit->setItemKeyEquivalent(copy, "c", control);
    const size_t paste = addAction(edit, "paste");
    edit->setItemKeyEquivalent(paste, "v", control);
    const size_t selectAll = edit->addItem(tr("Select All"), onPage([](FolderPage& page) { page.model().selectAll(); }));
    edit->setItemKeyEquivalent(selectAll, "a", control);
    edit->onAboutToShow = prepare;

    ui::Menu* view = m_mainMenu->addSubmenu(tr("View"));
    const size_t icons = view->addItem(tr("as Icons"), [] { Preferences::instance().setViewMethod(Preferences::Grid); });
    const size_t list = view->addItem(tr("as List"), [] { Preferences::instance().setViewMethod(Preferences::List); });
    view->addSeparator();
    ui::Menu* sort = view->addSubmenu(tr("Sort By"));
    view->addSeparator();
    const size_t hidden = addAction(view, "showHidden");
    view->addSeparator();
    const size_t refresh = view->addItem(tr("Refresh"), onPage([](FolderPage& page) { page.model().refresh(); }));
    view->setItemKeyEquivalent(refresh, "F5", 0);
    std::optional<size_t> details;
    if (browser) {
        view->addSeparator();
        details = view->addItem(tr("Details Pane"), [] {
            auto& preferences = Preferences::instance();
            preferences.setShowDetailsPane(!preferences.showDetailsPane());
        });
        view->setItemKeyEquivalent(*details, "p", alt);
    }
    view->onAboutToShow = [prepare, view, icons, list, hidden, details] {
        prepare();
        const Preferences& preferences = Preferences::instance();
        view->setItemChecked(icons, preferences.viewMethod() == Preferences::Grid);
        view->setItemChecked(list, preferences.viewMethod() == Preferences::List);
        if (details)
            view->setItemChecked(*details, preferences.showDetailsPane());
        if (ui::commandKeys())
            view->setItemKeyEquivalent(hidden, ".", ui::ControlModifier | ui::ShiftModifier);
        else
            view->setItemKeyEquivalent(hidden, "h", ui::ControlModifier);
    };
    sort->onAboutToShow = [this, sort] {
        sort->clear();
        FolderPage* page = currentPage();
        const bool trash = page && page->model().isTrash();
        Preferences& preferences = Preferences::instance();
        const int sortMode = trash ? preferences.trashSortMode() : preferences.sortMode();
        const auto sortItem = [&](const std::string& text, int mode) {
            const size_t index = sort->addItem(text, [trash, mode] {
                Preferences& preferences = Preferences::instance();
                if (trash)
                    preferences.setTrashSort(mode, preferences.trashSortDesc());
                else
                    preferences.setSort(mode, preferences.sortDesc());
            });
            sort->setItemChecked(index, sortMode == mode);
        };
        sortItem(tr("Name"), Preferences::Name);
        if (trash)
            sortItem(tr("Original Location"), Preferences::OriginalPath);
        sortItem(trash ? tr("Date Deleted") : tr("Date"), trash ? Preferences::DeletionTime : Preferences::ModifiedTime);
        if (!trash)
            sortItem(tr("Type"), Preferences::Type);
        sortItem(tr("Size"), Preferences::Size);
    };

    ui::Menu* go = m_mainMenu->addSubmenu(tr("Go"));
    const size_t back = go->addItem(tr("Back"), onPage([](FolderPage& page) { page.goBack(); }));
    const size_t forward = go->addItem(tr("Forward"), onPage([](FolderPage& page) { page.goForward(); }));
    const size_t enclosing = go->addItem(tr("Enclosing Folder"), onPage([](FolderPage& page) { page.model().up(); }));
    go->addSeparator();
    if (browser) {
        const size_t location = go->addItem(tr("Go to Location…"), [this] { m_pathBar->openEditor(); });
        go->setItemKeyEquivalent(location, "l", control);
    }
    const size_t server = go->addItem(tr("Connect to Server…"), [this] { m_sidebar->connectToServer(); });
    go->setItemKeyEquivalent(server, "k", control);
    go->onAboutToShow = [this, go, back, forward, enclosing, alt] {
        FolderPage* page = currentPage();
        go->setItemEnabled(back, page && page->model().canGoBack());
        go->setItemEnabled(forward, page && page->model().canGoForward());
        const bool command = ui::commandKeys();
        go->setItemKeyEquivalent(back, command ? "[" : "Left", command ? ui::ControlModifier : alt);
        go->setItemKeyEquivalent(forward, command ? "]" : "Right", command ? ui::ControlModifier : alt);
        go->setItemKeyEquivalent(enclosing, "Up", command ? ui::ControlModifier : alt);
    };

    ui::Menu* windowMenu = m_mainMenu->addSubmenu(tr("Window"));
    windowMenu->setRole(ui::MenuRole::Windows);
    windowMenu->addItem(tr("Minimize"), [this] { m_window->minimize(); });
    const size_t zoom = windowMenu->addItem(tr("Zoom"), [this] { m_window->setMaximized(!m_window->states().maximized); });
    if (!browser) {
        windowMenu->onAboutToShow = [this, windowMenu, zoom] {
            windowMenu->setItemEnabled(zoom, !m_fitted);
        };
        m_window->setMainMenu(m_mainMenu.get());
        return;
    }
    windowMenu->addSeparator();
    const size_t previousTab = windowMenu->addItem(tr("Show Previous Tab"), [this] {
        setCurrentTab((m_currentTab + tabCount() - 1) % std::max(1, tabCount()));
    });
    windowMenu->setItemKeyEquivalent(previousTab, "Tab", control | shift);
    const size_t nextTab = windowMenu->addItem(tr("Show Next Tab"), [this] {
        setCurrentTab((m_currentTab + 1) % std::max(1, tabCount()));
    });
    windowMenu->setItemKeyEquivalent(nextTab, "Tab", control);
    windowMenu->onAboutToShow = [this, windowMenu, previousTab, nextTab] {
        windowMenu->setItemEnabled(previousTab, tabCount() > 1);
        windowMenu->setItemEnabled(nextTab, tabCount() > 1);
    };

    m_window->setMainMenu(m_mainMenu.get());
}

void FolderWindow::openFolders(const std::vector<std::string>& paths)
{
    m_host->openFolders(paths);
}

void FolderWindow::showProperties(const FileItemList& items)
{
    m_host->showProperties(items, m_window.get());
}

void FolderWindow::showOpenWith(const std::string& url)
{
    m_host->showOpenWith(url, m_window.get());
}

void FolderWindow::confirmDelete(const std::vector<std::string>& urls)
{
    m_host->confirmDelete(urls, m_window.get());
}

void FolderWindow::confirmEmptyTrash()
{
    m_host->confirmEmptyTrash(m_window.get());
}

void FolderWindow::confirmLaunch(const std::string& path)
{
    m_host->confirmLaunch(path, m_window.get());
}

void FolderWindow::notify(const std::string& message)
{
    m_toast->show(message, std::chrono::milliseconds(3000));
}

void FolderWindow::openDiskImageWindow(const std::string& path)
{
    m_host->openDiskImageWindow(path);
}

} // namespace fm
