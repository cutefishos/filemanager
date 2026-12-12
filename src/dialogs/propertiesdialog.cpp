// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "dialogs/propertiesdialog.h"
#include "core/dates.h"
#include "core/permissions.h"
#include "core/standardfolders.h"

#include "base/i18n.h"
#include "ui/cell_layout.h"
#include "ui/check_box.h"
#include "ui/color_provider.h"
#include "ui/combo_box.h"
#include "ui/icon.h"
#include "ui/label.h"
#include "ui/painter.h"
#include "ui/text_area.h"
#include "ui/theme.h"
#include "ui/window_controls.h"

#include <algorithm>
#include <cmath>
#include <dirent.h>
#include <grp.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

using cutefish::i18n::tr;
using cutefish::i18n::trn;
using cutefish::i18n::trNoop;

namespace fm {

static constexpr double kSmallSpacing = 6;
static constexpr double kLargeSpacing = 12;
static constexpr double kAccessBoxHeight = 28;
static constexpr double kChevronSize = 12;
// The check box's own padding, kept on all but its trailing side.
static constexpr double kCheckPadding = 4;

// A line one device pixel high across the content.
class Separator : public ui::View
{
public:
    Separator() { setLayoutHints({.fillWidth = true}); }

    ui::SizeF sizeHint() const override { return {0, 1}; }
    double heightForWidth(double) const override { return 1; }

protected:
    void paint(ui::Painter& painter) override
    {
        const double height = 1 / painter.scale();
        painter.drawRoundedRect({0, ui::rounding::centeredStart(geometry().height, height), geometry().width, height},
                                {}, ui::color(ui::ColorId::Separator));
    }
};

// A check box's text set apart from it: a click on it toggles the box.
class ClickableLabel : public ui::Label
{
public:
    using ui::Label::Label;

    std::function<void()> onClicked;

    bool acceptsPointer() const override { return isEnabled(); }

protected:
    void pointerRelease(const ui::PointerEvent& event) override
    {
        if (event.button == ui::MouseButton::Left && localRect().contains(event.position) && onClicked)
            onClicked();
    }
};

// A section's title after a chevron that points down while it is open.
class Disclosure : public ui::View
{
public:
    explicit Disclosure(std::string text)
    {
        m_icon = addChild<ui::Icon>("chevron-right", kChevronSize);
        m_label = addChild<ui::Label>(std::move(text));
    }

    void setOpen(bool open) { m_icon->setIconName(open ? "chevron-down" : "chevron-right"); }

    std::function<void()> onClicked;

    ui::SizeF sizeHint() const override
    {
        const ui::SizeF text = m_label->sizeHint();
        return {kChevronSize + kSmallSpacing + std::ceil(text.width), std::max(kChevronSize, std::ceil(text.height))};
    }
    double heightForWidth(double) const override { return sizeHint().height; }
    bool acceptsPointer() const override { return true; }

protected:
    void layout() override
    {
        const double height = geometry().height;
        m_icon->setGeometry({0, std::round((height - kChevronSize) / 2), kChevronSize, kChevronSize});
        const ui::SizeF text = m_label->sizeHint();
        m_label->setGeometry({kChevronSize + kSmallSpacing, std::round((height - text.height) / 2),
                              std::ceil(text.width), text.height});
    }

    void pointerRelease(const ui::PointerEvent& event) override
    {
        if (event.button == ui::MouseButton::Left && localRect().contains(event.position) && onClicked)
            onClicked();
    }

private:
    ui::Icon* m_icon;
    ui::Label* m_label;
};

// What a copy of everything would take: files' sizes, folders walked.
static uint64_t totalSize(const std::string& path, const std::atomic_bool& cancelled)
{
    struct stat st;
    if (::lstat(path.c_str(), &st) != 0)
        return 0;
    if (!S_ISDIR(st.st_mode))
        return uint64_t(st.st_size);
    uint64_t total = 0;
    if (DIR* directory = ::opendir(path.c_str())) {
        while (dirent* entry = ::readdir(directory)) {
            if (cancelled.load())
                break;
            const std::string name = entry->d_name;
            if (name == "." || name == "..")
                continue;
            total += totalSize(path + '/' + name, cancelled);
        }
        ::closedir(directory);
    }
    return total;
}

static std::string userName(uid_t uid)
{
    std::vector<char> buffer(4096);
    passwd entry;
    passwd* found = nullptr;
    if (::getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &found) == 0 && found)
        return found->pw_name;
    return std::to_string(uid);
}

static std::string groupName(gid_t gid)
{
    std::vector<char> buffer(4096);
    group entry;
    group* found = nullptr;
    if (::getgrgid_r(gid, &entry, buffer.data(), buffer.size(), &found) == 0 && found)
        return found->gr_name;
    return std::to_string(gid);
}

PropertiesDialog::PropertiesDialog(FileItemList items)
    : FramelessDialog(tr("Properties"), true)
    , m_items(std::move(items))
{
    const bool multiple = m_items.size() > 1;
    const FileItem& first = *m_items.front();
    if (!multiple) {
        m_fileName = first.name;
        m_iconName = first.isDir ? "folder" : first.iconName;
        m_mimeType = first.mimeType;
        m_bytes = first.size;
        m_size = formatSize(first.size);
        m_location = parentPath(first.path);
        m_created = dates::detailTime(first.created);
        m_modified = dates::detailTime(first.modified);
        m_accessed = dates::detailTime(first.accessed);
        struct stat st;
        if (first.isLocalFile() && ::stat(first.path.c_str(), &st) == 0) {
            m_mode = st.st_mode & 07777;
            m_isDir = S_ISDIR(st.st_mode);
            m_isFile = S_ISREG(st.st_mode);
            m_canChangeMode = ::geteuid() == 0 || ::geteuid() == st.st_uid;
            m_owner = userName(st.st_uid);
            m_group = groupName(st.st_gid);
        }
    } else {
        m_fileName = trn("{n} file", "{n} files", m_items.size());
        m_location = parentPath(first.path);
        m_iconName = "unknown";
    }

    std::vector<std::string> paths;
    for (const FileItemPtr& item : m_items)
        paths.push_back(item->path);
    m_sizeJob = base::ThreadPool::global().run(
            [paths, cancelled = m_cancelled] {
                uint64_t total = 0;
                for (const std::string& path : paths)
                    total += totalSize(path, *cancelled);
                return total;
            },
            [this](uint64_t total) {
                m_bytes = total;
                m_size = formatSize(total);
                if (m_sizeLabel) {
                    m_sizeLabel->setText(m_size);
                    fit();
                }
            });

    // A title bar for the window controls, their first centre 16 in.
    setHeader(ui::window_controls::kDialogHeaderHeight, 0);
    setPadding(kLargeSpacing * 1.5, kSmallSpacing, kLargeSpacing * 2 - kSmallSpacing);
    setContentFactory([this] { return createContent(); }, 0, 0);
    onCloseRequested = [this] {
        hide();
        if (onDone)
            onDone();
    };
}

PropertiesDialog::~PropertiesDialog()
{
    m_cancelled->store(true);
}

void PropertiesDialog::retranslate()
{
    setTitle(tr("Properties"));
    if (m_items.size() > 1)
        m_fileName = trn("{n} file", "{n} files", m_items.size());
    if (m_bytes)
        m_size = formatSize(*m_bytes);
    rebuildContent();
}

std::unique_ptr<ui::View> PropertiesDialog::createContent()
{
    auto layout = std::make_unique<ui::ColumnLayout>();
    layout->setSpacing(kLargeSpacing);

    struct Row
    {
        std::string label;
        std::string value;
        bool wrap = false;
        bool size = false;
    };
    std::vector<Row> rows = {
        {trNoop("Type:"), m_mimeType},
        {trNoop("Location:"), m_location, true},
        {trNoop("Size:"), m_size.empty() ? std::string(tr("Calculating…")) : m_size, false, true},
        {trNoop("Created:"), m_created},
        {trNoop("Modified:"), m_modified},
        {trNoop("Accessed:"), m_accessed},
    };

    // Hidden rows leave the grid, so the label column is measured over all, the
    // permission rows' too.
    std::vector<std::string> labels;
    for (const Row& row : rows)
        labels.push_back(row.label);
    if (m_mode)
        labels.insert(labels.end(), {trNoop("Owner:"), trNoop("Group:"), trNoop("Everyone:")});
    double labelWidth = 48;
    for (const std::string& text : labels) {
        ui::Label probe(tr(text.c_str()));
        if (window())
            probe.setTextLayoutMode(window()->textLayoutMode());
        labelWidth = std::max(labelWidth, probe.sizeHint().width);
    }

    // The icon ends where the labels do and the name starts where the values do.
    auto* header = layout->addChild<ui::RowLayout>();
    header->setSpacing(kLargeSpacing);
    auto* iconBox = header->addChild<ui::View>();
    iconBox->setLayoutHints({.preferredWidth = labelWidth, .preferredHeight = 48});
    auto* icon = iconBox->addChild<ui::ThemeIcon>(m_iconName, 48);
    icon->setGeometry({std::ceil(labelWidth) - 48, 0, 48, 48});
    auto* name = header->addChild<ui::TextArea>(m_fileName);
    name->setReadOnly(true);
    name->setFrameVisible(false);
    name->setPadding({0, 0, 0, 0});
    name->setWrapMode(ui::TextArea::WrapMode::WrapAnywhere);
    name->setLayoutHints({.fillWidth = true, .verticalAlignment = ui::Alignment::Center});

    auto* form = layout->addChild<ui::GridLayout>(2);
    form->setColumnSpacing(kLargeSpacing);
    form->setRowSpacing(kLargeSpacing);
    form->setLayoutHints({.fillWidth = true, .verticalAlignment = ui::Alignment::Start});
    for (const Row& row : rows) {
        // A row without a value is left out; location and size always show.
        const bool shown = !row.value.empty() || row.label == "Location:" || row.size;
        if (!shown)
            continue;
        auto* label = form->addChild<ui::Label>(tr(row.label.c_str()));
        label->setColor(ui::ColorId::DisabledText);
        label->setTextAlignment(ui::Label::TextAlignment::Right);
        label->setLayoutHints({.preferredWidth = labelWidth, .horizontalAlignment = ui::Alignment::End});
        auto* value = form->addChild<ui::TextArea>(row.value);
        value->setReadOnly(true);
        value->setFrameVisible(false);
        value->setPadding({0, 0, 0, 0});
        value->setWrapMode(row.wrap ? ui::TextArea::WrapMode::Wrap : ui::TextArea::WrapMode::NoWrap);
        if (row.wrap)
            value->setLayoutHints({.fillWidth = true});
        if (row.size)
            m_sizeLabel = value;
    }
    addPermissions(layout.get(), labelWidth);
    return layout;
}

void PropertiesDialog::addPermissions(ui::View* layout, double labelWidth)
{
    for (ui::ComboBox*& box : m_accessBoxes)
        box = nullptr;
    m_executableBox = nullptr;
    m_permissionsForm = nullptr;
    if (!m_mode)
        return;

    layout->addChild<Separator>();
    auto* disclosure = layout->addChild<Disclosure>(tr("Permissions"));
    disclosure->setOpen(m_permissionsShown);

    auto* form = layout->addChild<ui::GridLayout>(2);
    form->setColumnSpacing(kLargeSpacing);
    form->setRowSpacing(kSmallSpacing);
    form->setLayoutHints({.fillWidth = true});
    form->setVisible(m_permissionsShown);
    m_permissionsForm = form;
    disclosure->onClicked = [this, disclosure] {
        m_permissionsShown = !m_permissionsShown;
        disclosure->setOpen(m_permissionsShown);
        m_permissionsForm->setVisible(m_permissionsShown);
        fit();
    };

    struct Row
    {
        const char* label;
        std::string name;
    };
    const Row rows[] = {
        {trNoop("Owner:"), m_owner},
        {trNoop("Group:"), m_group},
        {trNoop("Everyone:"), {}},
    };
    std::vector<std::string> levels = {tr("Read & Write"), tr("Read Only"), tr("No Access")};
    // Only bits no level describes get an item for them.
    for (permissions::Who who : {permissions::Who::Owner, permissions::Who::Group, permissions::Who::Others}) {
        if (permissions::access(*m_mode, who, m_isDir) == permissions::Access::Custom) {
            levels.push_back(tr("Custom"));
            break;
        }
    }

    double boxWidth = 0;
    for (int i = 0; i < 3; ++i) {
        auto* label = form->addChild<ui::Label>(tr(rows[i].label));
        label->setColor(ui::ColorId::DisabledText);
        label->setTextAlignment(ui::Label::TextAlignment::Right);
        label->setLayoutHints({.preferredWidth = labelWidth, .horizontalAlignment = ui::Alignment::End});

        auto* value = form->addChild<ui::RowLayout>();
        value->setSpacing(kSmallSpacing * 1.5);
        auto* box = value->addChild<ui::ComboBox>(levels);
        box->setEnabled(m_canChangeMode);
        const auto who = permissions::Who(i);
        box->onActivated = [this, who](int index) {
            if (index < int(permissions::Access::Custom))
                setMode(permissions::withAccess(*m_mode, who, permissions::Access(index), m_isDir));
            else
                updatePermissions();
        };
        m_accessBoxes[i] = box;
        boxWidth = std::max(boxWidth, box->sizeHint().width);
        if (!rows[i].name.empty()) {
            auto* name = value->addChild<ui::Label>(rows[i].name);
            name->setColor(ui::ColorId::DisabledText);
            name->setElide(ui::Label::Elide::Right);
        }
    }
    for (ui::ComboBox* box : m_accessBoxes)
        box->setLayoutHints({.preferredWidth = boxWidth, .preferredHeight = kAccessBoxHeight});

    if (m_isFile) {
        m_executableBox = form->addChild<ui::CheckBox>();
        m_executableBox->setEnabled(m_canChangeMode);
        // The box ends where the labels above do.
        m_executableBox->setPadding({kCheckPadding, kCheckPadding, 0, kCheckPadding});
        m_executableBox->setLayoutHints({.horizontalAlignment = ui::Alignment::End});
        m_executableBox->onToggled = [this](bool checked) {
            setMode(permissions::withExecutable(*m_mode, checked));
        };
        auto* text = form->addChild<ClickableLabel>(tr("Allow running as a program"));
        text->setEnabled(m_canChangeMode);
        if (!m_canChangeMode)
            text->setColor(ui::ColorId::DisabledText);
        text->onClicked = [this] { setMode(permissions::withExecutable(*m_mode, !m_executableBox->isChecked())); };
    }
    updatePermissions();
}

void PropertiesDialog::setMode(mode_t mode)
{
    if (::chmod(m_items.front()->path.c_str(), mode) == 0)
        m_mode = mode;
    updatePermissions();
}

void PropertiesDialog::updatePermissions()
{
    for (int i = 0; i < 3; ++i) {
        if (m_accessBoxes[i])
            m_accessBoxes[i]->setCurrentIndex(int(permissions::access(*m_mode, permissions::Who(i), m_isDir)));
    }
    if (m_executableBox)
        m_executableBox->setChecked(permissions::isExecutable(*m_mode));
}

} // namespace fm
