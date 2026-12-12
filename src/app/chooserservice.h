// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"

#include "base/dbus.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fm {

class ChooserWindow;
class FileChooser;
class OpenWithDialog;

// org.cutefish.FileChooser: xdg-desktop-portal-cutefish's file and application
// choosers, served by the session daemon. Open and ChooseApplication take the
// request as a JSON object and reply with the result once the dialog is
// answered or closed.
class ChooserService
{
public:
    explicit ChooserService(base::dbus::Connection* bus);
    ~ChooserService();

    bool hasDialogs() const { return !m_dialogs.empty(); }

private:
    struct Dialog;

    void open(base::dbus::MethodCall& call);
    void chooseApplication(base::dbus::MethodCall& call);
    void updateChoices(const std::string& caller, const std::string& id, const std::vector<std::string>& choices);
    bool isOpen(const std::string& caller, const std::string& id) const;
    void cancel(Dialog* dialog);
    void close(const std::string& caller, const std::string& id);
    void finished(Dialog* dialog, const std::string& result);
    void watch(const std::string& caller);

    base::dbus::Connection* m_bus;
    base::dbus::Object m_object;
    std::vector<std::unique_ptr<Dialog>> m_dialogs;
    std::map<std::string, base::dbus::NameWatch> m_callers;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace fm
