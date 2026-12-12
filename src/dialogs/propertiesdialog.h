// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/fileitem.h"
#include "dialogs/framelessdialog.h"

#include "base/thread_pool.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <sys/types.h>

namespace cutefish::ui {
class CheckBox;
class ComboBox;
class Label;
class TextArea;
}

namespace fm {

// The item's icon and
// name, then type, location, size (counted on a worker for folders and
// several items), and its times. A single item also shows, folded away until
// asked for, who may read and write it, which its owner can change.
class PropertiesDialog : public FramelessDialog
{
public:
    explicit PropertiesDialog(FileItemList items);
    ~PropertiesDialog() override;

    void retranslate() override;

    std::function<void()> onDone;

private:
    std::unique_ptr<ui::View> createContent();
    void addPermissions(ui::View* layout, double labelWidth);
    void setMode(mode_t mode);
    void updatePermissions();

    FileItemList m_items;
    std::string m_fileName;
    std::string m_iconName;
    std::string m_mimeType;
    std::string m_location;
    std::string m_size;
    // What m_size reads, once known.
    std::optional<uint64_t> m_bytes;
    std::string m_created;
    std::string m_modified;
    std::string m_accessed;
    ui::TextArea* m_sizeLabel = nullptr;
    // From stat(), for a single item; unset when it could not be read.
    std::optional<mode_t> m_mode;
    bool m_isDir = false;
    bool m_isFile = false;
    bool m_canChangeMode = false;
    std::string m_owner;
    std::string m_group;
    // Owner, group and everyone else.
    bool m_permissionsShown = false;
    ui::View* m_permissionsForm = nullptr;
    ui::ComboBox* m_accessBoxes[3] = {};
    ui::CheckBox* m_executableBox = nullptr;
    base::Job m_sizeJob;
    std::shared_ptr<std::atomic_bool> m_cancelled = std::make_shared<std::atomic_bool>(false);
};

} // namespace fm
