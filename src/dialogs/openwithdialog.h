// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/launcher.h"
#include "dialogs/framelessdialog.h"

#include <functional>
#include <string>
#include <vector>

namespace cutefish::ui {
class CheckBox;
class ListView;
}

namespace fm {

// The applications for a file, the default
// first, to open it with once or from now on.
class OpenWithDialog : public FramelessDialog
{
public:
    OpenWithDialog(std::string path, std::string mimeType);
    // Chooses one of the applications for another program instead of opening
    // anything: onChosen gets its desktop file id, or empty when cancelled.
    OpenWithDialog(std::vector<launcher::Application> applications, const std::string& current);

    // The application chosen and Set as default stay.
    void retranslate() override;
    // The current application stays when it is still among them.
    void setApplications(std::vector<launcher::Application> applications);
    void cancel() { done(); }

    std::function<void()> onDone;
    std::function<void(const std::string& desktopFile, const std::string& token)> onChosen;

private:
    std::unique_ptr<ui::View> createContent();
    void openApplication();
    void done();
    std::string currentDesktopFile() const;
    void select(const std::string& desktopFile);

    std::string m_path;
    std::string m_mimeType;
    bool m_choosing = false;
    std::shared_ptr<bool> m_pendingChoice;
    std::vector<launcher::Application> m_applications;
    int m_current = 0;
    ui::ListView* m_list = nullptr;
    ui::CheckBox* m_default = nullptr;
};

} // namespace fm
