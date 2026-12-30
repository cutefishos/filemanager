// SPDX-License-Identifier: BSD-3-Clause

#include "views/detailspane.h"
#include "views/detailslayout.h"
#include "core/dates.h"
#include "core/standardfolders.h"
#include "core/thumbnails.h"
#include "model/foldermodel.h"
#include "preview/previewcontroller.h"

#include "base/i18n.h"
#include "base/mime_database.h"
#include "ui/color_provider.h"
#include "ui/icon.h"
#include "ui/image_view.h"
#include "ui/image_info.h"
#include "ui/label.h"
#include "ui/painter.h"
#include "ui/theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>

namespace fm {

using cutefish::i18n::tr;
using cutefish::i18n::trn;

namespace {
using detailslayout::kMargin;
using detailslayout::kColumnGap;
constexpr size_t kResolutionField = 1;
constexpr double kTextInset = 12;

class PreviewBadge : public ui::Label
{
public:
    PreviewBadge()
    {
        setWeight(600);
        setColor(ui::Color::rgb(0xffffff));
        setTextAlignment(TextAlignment::Center);
        setVerticallyCentered(true);
    }

protected:
    void paint(ui::Painter& painter) override
    {
        if (geometry().width <= 0 || geometry().height <= 0)
            return;
        painter.fillRoundedRect(localRect(), 5, ui::Color::rgb(0x16222c).withAlpha(0.78));
        ui::Label::paint(painter);
    }
};

std::string formatBadge(const FileItem& item)
{
    if (!item.mimeType.starts_with("image/"))
        return {};
    const auto dot = item.name.rfind('.');
    if (dot == std::string::npos)
        return {};
    std::string suffix = item.name.substr(dot + 1);
    if (suffix.empty() || suffix.size() > 6)
        return {};
    for (char& c : suffix) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte >= 128 || !std::isalnum(byte))
            return {};
        c = char(std::toupper(byte));
    }
    return suffix == "JPEG" ? "JPG" : suffix;
}
}

class DetailsPane::Column : public ui::View
{
public:
    Column()
    {
        // Same toolkit glyph treatment as the other toolbar buttons, mirrored
        // to indicate a right-hand rather than a left-hand sidebar.
        static const bool glyphRegistered = [] {
            ui::Icon::registerGlyph("filemanager-details-pane",
                R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none"><rect x="5.5" y="7.5" width="13" height="9" rx="2" stroke="currentColor"/><path d="M14.5 7.5v9" stroke="currentColor"/></svg>)svg");
            return true;
        }();
        (void)glyphRegistered;
        section = addChild<ui::Label>();
        section->setName("detailsSection");
        section->setWeight(600);
        emptyIcon = addChild<ui::Icon>("filemanager-details-pane", 32);
        emptyIcon->setName("detailsEmptyIcon");
        prompt = addChild<ui::Label>();
        prompt->setWrap(true);
        prompt->setTextAlignment(ui::Label::TextAlignment::Center);
        icon = addChild<ui::ThemeIcon>(std::string(), 96);
        icon->setName("detailsFileIcon");
        icon->setImageProviderLookup(true);
        image = addChild<ui::ImageView>();
        image->setFillMode(ui::ImageView::FillMode::PreserveAspectFit);
        image->setName("detailsPreviewImage");
        image->setCornerRadius(12);
        badge = addChild<PreviewBadge>();
        badge->setName("detailsPreviewBadge");
        excerpt = addChild<ui::Label>();
        excerpt->setName("detailsExcerpt");
        excerpt->setWrap(true);
        excerpt->setWrapAnywhere(true);
        excerpt->setMaximumLineCount(8);
        name = addChild<ui::Label>();
        name->setName("detailsFileName");
        name->setWeight(600);
        name->setTextAlignment(ui::Label::TextAlignment::Left);
        name->setWrap(true);
        name->setWrapAnywhere(true);
        // Long names stay readable without pushing the entire details section away.
        name->setMaximumLineCount(3);
        type = addChild<ui::Label>();
        type->setName("detailsFileType");
        type->setWrap(true);
        type->setWrapAnywhere(true);
        for (auto& field : fields) {
            field.caption = addChild<ui::Label>();
            field.caption->setWrap(true);
            field.caption->setWrapAnywhere(true);
            field.value = addChild<ui::Label>();
            field.value->setWrap(true);
            field.value->setWrapAnywhere(true);
        }
        fields[0].caption->setName("detailsFileSizeCaption");
        fields[0].value->setName("detailsFileSize");
        fields[kResolutionField].value->setName("detailsResolution");
        fields[2].value->setName("detailsModified");
        fields[3].value->setName("detailsCreated");
        fields[4].value->setName("detailsLocation");
        syncTypography();
    }

    void setField(size_t i, const std::string& caption, const std::string& value)
    {
        fields[i].caption->setText(caption);
        fields[i].value->setText(value);
        fields[i].caption->setVisible(!value.empty());
        fields[i].value->setVisible(!value.empty());
    }

    double heightForWidth(double width) const override
    {
        syncTypography();
        return arrange(width, false);
    }

    ui::Label* section;
    ui::Label* type;
    double imageAspect = 1.5;
    ui::Label* prompt;
    ui::Icon* emptyIcon;
    ui::ThemeIcon* icon;
    ui::ImageView* image;
    PreviewBadge* badge;
    ui::Label* excerpt;
    ui::Label* name;
    struct Field { ui::Label* caption; ui::Label* value; };
    std::array<Field, 5> fields;

protected:
    void layout() override
    {
        const auto& theme = ui::Theme::current();
        syncTypography();
        type->setColor(theme.disabledText);
        prompt->setColor(theme.disabledText);
        emptyIcon->setColor(theme.disabledText);
        for (auto& field : fields)
            field.caption->setColor(theme.disabledText);
        arrange(geometry().width, true);
    }

    void paint(ui::Painter& painter) override
    {
        const auto& theme = ui::Theme::current();
        if (emptyIcon->isVisible()) {
            const auto icon = emptyIcon->geometry();
            painter.fillRoundedRect({icon.x - 12, icon.y - 12, icon.width + 24, icon.height + 24},
                                    theme.bigRadius, theme.alternateBackground);
        }
        if (excerpt->isVisible()) {
            const auto text = excerpt->geometry();
            painter.fillRoundedRect({text.x - kTextInset, text.y - kTextInset,
                                     text.width + 2 * kTextInset, text.height + 2 * kTextInset},
                                    theme.mediumRadius, theme.alternateBackground);
        }
        if (section->isVisible()) {
            const double inner = std::max(0.0, geometry().width - 2 * kMargin);
            const auto separator = ui::color(ui::ColorId::Separator);
            painter.drawHorizontalLine(kMargin, section->geometry().y - 12, inner, separator);
            // Draw rules only between rows that are present.
            const Field* previous = nullptr;
            for (const auto& field : fields) {
                if (!field.value->isVisible())
                    continue;
                if (previous)
                    painter.drawHorizontalLine(kMargin, field.caption->geometry().y - 7, inner, separator);
                previous = &field;
            }
        }
    }

private:
    void syncTypography() const
    {
        const double fontSize = ui::Theme::current().fontSize();
        name->setFontSize(fontSize + 4);
        section->setFontSize(fontSize + 1);
        badge->setFontSize(std::max(10.0, fontSize - 2));
    }

    double arrange(double width, bool place) const
    {
        const double inner = std::max(1.0, width - 2 * kMargin);
        double y = kMargin;
        const auto label = [&](ui::Label* view, double gap) {
            if (!view->isVisible())
                return;
            const double h = std::ceil(view->heightForWidth(inner));
            if (place)
                view->setGeometry({kMargin, y, inner, h});
            y += h + gap;
        };
        if (emptyIcon->isVisible()) {
            const double promptHeight = std::ceil(prompt->heightForWidth(inner));
            const double groupHeight = 56 + 14 + promptHeight;
            y = place ? std::max(kMargin, (geometry().height - groupHeight) / 2) : kMargin;
            if (place)
                emptyIcon->setGeometry({(width - 32) / 2, y + 12, 32, 32});
            y += 56 + 14;
            label(prompt, 0);
            return y + kMargin;
        }
        if (icon->isVisible() || image->isVisible()) {
            const double previewHeight = detailslayout::previewHeight(inner, image->isVisible(), imageAspect);
            if (place) {
                icon->setGeometry({(width - 96) / 2, y + (previewHeight - 96) / 2, 96, 96});
                const double fitWidth = std::min(inner, previewHeight * imageAspect);
                const double fitHeight = std::min(previewHeight, inner / imageAspect);
                const double imageX = (width - fitWidth) / 2;
                const double imageY = y + (previewHeight - fitHeight) / 2;
                image->setGeometry({imageX, imageY, fitWidth, fitHeight});
                const auto tag = badge->sizeHint();
                const double tagWidth = std::max(40.0, std::ceil(tag.width) + 16);
                const double tagHeight = std::max(20.0, std::ceil(tag.height) + 6);
                if (badge->isVisible() && fitWidth >= tagWidth + 20 && fitHeight >= tagHeight + 20)
                    badge->setGeometry({imageX + 10, imageY + fitHeight - tagHeight - 10, tagWidth, tagHeight});
                else
                    badge->setGeometry({0, 0, 0, 0});
            }
            y += previewHeight + 16;
        }
        if (excerpt->isVisible()) {
            const double textWidth = std::max(1.0, inner - 2 * kTextInset);
            const double h = std::ceil(excerpt->heightForWidth(textWidth));
            if (place)
                excerpt->setGeometry({kMargin + kTextInset, y + kTextInset, textWidth, h});
            y += h + 2 * kTextInset + 16;
        }
        label(name, 4);
        label(type, 24);
        label(section, 14);

        double widestCaption = 0;
        for (const auto& field : fields)
            if (field.caption->isVisible())
                widestCaption = std::max(widestCaption, field.caption->sizeHint().width);
        const auto columns = detailslayout::columns(inner, widestCaption, ui::Theme::current().fontSize());
        for (const auto& field : fields) {
            if (!field.value->isVisible())
                continue;
            if (columns.stacked) {
                if (place)
                    field.value->setTextAlignment(ui::Label::TextAlignment::Left);
                label(field.caption, 3);
                label(field.value, 14);
            } else {
                const double captionHeight = std::ceil(field.caption->heightForWidth(columns.caption));
                const double valueHeight = std::ceil(field.value->heightForWidth(columns.value));
                if (place) {
                    field.value->setTextAlignment(ui::Label::TextAlignment::Right);
                    field.caption->setGeometry({kMargin, y, columns.caption, captionHeight});
                    field.value->setGeometry({kMargin + columns.caption + kColumnGap, y, columns.value, valueHeight});
                }
                y += std::max(captionHeight, valueHeight) + 14;
            }
        }
        return y + kMargin;
    }
};

DetailsPane::DetailsPane()
    : m_column(setContent<Column>())
{
    setName("detailsPane");
    auto hints = m_column->layoutHints();
    hints.fillHeight = true;
    m_column->setLayoutHints(hints);
    setBottomCornerRadius(ui::Theme::current().windowRadius);
    updateSelection(nullptr);
}

void DetailsPane::updateSelection(FolderModel* model)
{
    const int count = model ? model->selectionCount() : 0;
    const auto rows = count == 1 ? model->selectedRows() : std::vector<int>();
    const int row = rows.size() == 1 ? rows.front() : -1;
    const bool currentFolder = model && count == 0 && !model->url().empty();
    FileItemPtr item = row >= 0 ? model->item(row) : nullptr;
    if (currentFolder) {
        // Reuse the lister's root snapshot rather than stat'ing or walking a
        // directory on the UI thread. A new URL may not have a root snapshot
        // yet; still show its name, icon and location, without stale dates.
        const auto& root = model->rootItem();
        const std::string url = FolderModel::resolve(model->url());
        const bool sameRoot = root.url == url
                || (model->url().starts_with('/') && !root.path.empty()
                    && cleanPath(root.path) == cleanPath(model->url()));
        FileItem folder = sameRoot ? root : FileItem {};
        folder.url = url;
        folder.path = model->url();
        folder.isDir = true;
        folder.isFile = false;
        if (folder.path.starts_with('/')) {
            const auto standardIcon = standardFolderIconName(folder.path);
            if (!standardIcon.empty())
                folder.iconName = standardIcon;
        }
        if (model->isTrash())
            folder.iconName = "user-trash";
        if (folder.iconName.empty())
            folder.iconName = "folder";
        item = std::make_shared<const FileItem>(std::move(folder));
    }

    m_column->section->setText(tr("Details"));
    m_column->section->setVisible(bool(item));
    m_column->prompt->setText(count > 1 ? trn("{n} item selected", "{n} items selected", count)
                                        : tr("Select a file to preview"));
    m_column->emptyIcon->setVisible(!item);
    m_column->prompt->setVisible(!item);
    m_column->name->setVisible(bool(item));
    m_column->name->setText(currentFolder ? model->folderName()
                            : item ? model->displayName(row) : std::string());
    m_column->type->setVisible(bool(item));
    m_column->type->setText(currentFolder ? tr("Folder")
                            : item ? model->fileTypeText(row) : std::string());

    std::string itemCount;
    if (currentFolder) {
        // Count what the active listing actually contains; a search is not
        // the folder's item count. Never show a misleading zero while loading.
        if (model->status() == FolderModel::Status::Ready)
            itemCount = std::to_string(model->count());
        else if (model->status() == FolderModel::Status::Listing)
            itemCount = tr("Calculating…");
        m_column->setField(0, model->searchText().empty() ? tr("Items") : tr("Results"), itemCount);
    } else {
        m_column->setField(0, item && item->isDir ? tr("Items") : tr("Size"),
                           item ? model->fileSizeText(row) : std::string());
    }
    m_column->setField(kResolutionField, tr("Resolution"), m_column->fields[kResolutionField].value->text());
    m_column->setField(2, tr("Modified"), item ? dates::columnTime(item->modified) : std::string());
    m_column->setField(3, tr("Created"), item ? dates::columnTime(item->created) : std::string());
    m_column->setField(4, tr("Location"), currentFolder ? model->url()
                       : item ? parentPath(item->path) : std::string());

    const bool thumbnail = item && row >= 0 && model->showsThumbnail(row);
    updatePreview(item, thumbnail);
    m_column->requestLayout();
    requestLayout();
}

void DetailsPane::updatePreview(const FileItemPtr& item, bool thumbnail)
{
    // Refresh metadata without restarting a thumbnail for a mere sort or
    // folder-size update. A modified file or selection invalidates the preview.
    const bool same = item && m_item && item->url == m_item->url && item->path == m_item->path && item->sameStat(*m_item)
            && item->mimeType == m_item->mimeType && item->iconName == m_item->iconName
            && thumbnail == m_thumbnail;
    if (same || (!item && !m_item)) {
        if (!item) {
            m_column->icon->setVisible(false);
            m_column->image->setVisible(false);
            m_column->badge->setVisible(false);
            m_column->excerpt->setVisible(false);
        }
        return;
    }
    m_loading.reset();
    m_textJob.cancel();
    m_imageInfoJob.cancel();
    m_item = item;
    m_thumbnail = thumbnail;
    setScrollPosition({0, 0});
    m_column->icon->setVisible(bool(item));
    m_column->image->setVisible(false);
    m_column->badge->setVisible(false);
    m_column->badge->setText(item ? formatBadge(*item) : std::string());
    m_column->image->setImage({});
    m_column->imageAspect = 1.5;
    m_column->setField(kResolutionField, tr("Resolution"), {});
    m_column->excerpt->setVisible(false);
    m_column->excerpt->setText({});
    if (!item)
        return;

    m_column->icon->setIconName(item->iconName.empty() ? (item->isDir ? "folder" : "unknown") : item->iconName);
    const bool textPreview = item->isFile && item->isLocalFile() && !thumbnails::isOnMount(item->path)
            && base::mime::inherits(item->mimeType, "text/plain");
    // Read original image dimensions from its header, not from the scaled
    // thumbnail. Avoid I/O on remote and mounted files, as in the grid.
    if (item->isFile && item->isLocalFile() && item->mimeType.starts_with("image/")
        && !thumbnails::isOnMount(item->path)) {
        m_imageInfoJob = base::runInThread([path = item->path, mime = item->mimeType] {
            return ui::readImageInfo(path, mime);
        }, [this](ui::ImageInfo info) {
            if (!info.readable || info.width <= 0 || info.height <= 0)
                return;
            m_column->setField(kResolutionField, tr("Resolution"),
                               std::to_string(info.width) + " × " + std::to_string(info.height));
            if (!m_column->image->isVisible())
                m_column->imageAspect = double(info.width) / info.height;
            m_column->requestLayout();
            requestLayout();
        });
    }
    if (thumbnail && !textPreview) {
        // One bounded, high-DPI request, independent of resize; use the same
        // cache as the icon grid. The old subscription is dropped on selection.
        constexpr int size = 1024;
        const auto show = [this](const ui::Bitmap& bitmap) {
            if (bitmap.isNull())
                return;
            const auto image = bitmap.converted(ui::Bitmap::Format::Argb32Premultiplied);
            m_column->image->setPixels(image.width(), image.height(), reinterpret_cast<const uint32_t*>(image.bits()),
                                       image.stride(), true);
            m_column->imageAspect = double(image.width()) / image.height();
            m_column->image->setVisible(true);
            m_column->badge->setVisible(!m_column->badge->text().empty());
            m_column->icon->setVisible(false);
            m_column->requestLayout();
            requestLayout();
        };
        const auto cached = thumbnails::cached(item->path, item->modified, size, size);
        if (!cached.isNull())
            show(cached);
        else
            m_loading = thumbnails::load(item->path, item->modified, size, size, show);
    } else if (textPreview) {
        // Reuse Quick Look's bounded, encoding-aware text reader off the UI
        // thread. The pane shows only an excerpt, never executes the file.
        m_textJob = base::runInThread([url = item->url] { return describeFile(url); },
                                     [this](PreviewFile file) {
            if (file.kind != PreviewFile::Kind::Text || file.text.empty())
                return;
            if (file.text.size() > 4096) {
                size_t end = 4096;
                while (end > 0 && (static_cast<unsigned char>(file.text[end]) & 0xc0) == 0x80)
                    --end;
                file.text.resize(end);
            }
            m_column->excerpt->setText(std::move(file.text));
            m_column->excerpt->setVisible(true);
            m_column->icon->setVisible(false);
            m_column->requestLayout();
            requestLayout();
        });
    }
}

void DetailsPane::paint(ui::Painter& painter)
{
    painter.fillRect(localRect(), ui::Theme::current().background);
    painter.fillRect({0, 0, 1 / painter.scale(), geometry().height}, ui::color(ui::ColorId::Separator));
}

} // namespace fm
