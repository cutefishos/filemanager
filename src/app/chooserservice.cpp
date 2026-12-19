// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "app/chooserservice.h"
#include "chooser/chooserwindow.h"
#include "chooser/filechooser.h"
#include "core/launcher.h"
#include "dialogs/openwithdialog.h"

#include "base/event_loop.h"
#include "base/json.h"

#include <algorithm>

namespace fm {

struct ChooserService::Dialog
{
    std::string caller;
    std::string id;
    std::unique_ptr<FileChooser> chooser;
    std::unique_ptr<ChooserWindow> window;
    std::unique_ptr<OpenWithDialog> applications;
    // The delayed reply's call.
    std::unique_ptr<base::dbus::MethodCall> call;
    base::Subscription finished;
};

ChooserService::ChooserService(base::dbus::Connection* bus)
    : m_bus(bus)
    , m_object(bus, "/org/cutefish/FileChooser", "org.cutefish.FileChooser")
{
    m_object.addMethod("Open", "ss", "s", [this](base::dbus::MethodCall& call) { open(call); });
    m_object.addMethod("ChooseApplication", "ss", "s",
                       [this](base::dbus::MethodCall& call) { chooseApplication(call); });
    m_object.addMethod("UpdateChoices", "sas", "", [this](base::dbus::MethodCall& call) {
        std::string id;
        std::vector<std::string> choices;
        call.read(id, choices);
        updateChoices(call.message().sender(), id, choices);
        call.reply();
    });
    m_object.addMethod("Close", "s", "", [this](base::dbus::MethodCall& call) {
        std::string id;
        call.read(id);
        close(call.message().sender(), id);
        call.reply();
    });
    m_object.publish();
}

ChooserService::~ChooserService()
{
    *m_alive = false;
}

void ChooserService::open(base::dbus::MethodCall& call)
{
    std::string id;
    std::string text;
    call.read(id, text);
    const std::string caller = call.message().sender();
    const std::optional<base::json::Value> request = base::json::Value::parse(text);
    if (!request || !request->isObject() || !FileChooser::isValidRequest(*request) || isOpen(caller, id)) {
        call.replyError("org.freedesktop.DBus.Error.InvalidArgs", "Invalid file chooser request");
        return;
    }

    auto dialog = std::make_unique<Dialog>();
    Dialog* raw = dialog.get();
    raw->caller = caller;
    raw->id = id;
    raw->call = std::make_unique<base::dbus::MethodCall>(call);
    raw->chooser = std::make_unique<FileChooser>(*request);
    raw->finished = raw->chooser->finished.connect(
            [this, raw](const base::json::Value& result) { finished(raw, result.serialize()); });
    raw->window = std::make_unique<ChooserWindow>(*raw->chooser);
    m_dialogs.push_back(std::move(dialog));
    watch(caller);
    raw->window->show();
}

static std::vector<std::string> choiceIds(const base::json::Value& choices)
{
    std::vector<std::string> ids;
    for (const base::json::Value& choice : choices.toArray()) {
        if (choice.isString())
            ids.push_back(choice.toString());
    }
    return ids;
}

void ChooserService::chooseApplication(base::dbus::MethodCall& call)
{
    std::string id;
    std::string text;
    call.read(id, text);
    const std::string caller = call.message().sender();
    const std::optional<base::json::Value> request = base::json::Value::parse(text);
    if (!request || !request->isObject() || !(*request)["choices"].isArray() || isOpen(caller, id)) {
        call.replyError("org.freedesktop.DBus.Error.InvalidArgs", "Invalid application chooser request");
        return;
    }

    auto dialog = std::make_unique<Dialog>();
    Dialog* raw = dialog.get();
    raw->caller = caller;
    raw->id = id;
    raw->call = std::make_unique<base::dbus::MethodCall>(call);
    raw->applications = std::make_unique<OpenWithDialog>(launcher::applicationsById(choiceIds((*request)["choices"])),
                                                         (*request)["last_choice"].toString());
    raw->applications->onChosen = [this, raw](const std::string& choice, const std::string& token) {
        base::json::Value result = base::json::Value::object();
        result.insert("response", choice.empty() ? 1 : 0);
        if (!choice.empty())
            result.insert("choice", choice);
        if (!choice.empty() && !token.empty())
            result.insert("activation_token", token);
        finished(raw, result.serialize());
    };
    const std::string parent = (*request)["parent_window"].toString();
    if (parent.starts_with("wayland:"))
        raw->applications->setForeignParent(parent, (*request)["modal"].toBool(true));
    m_dialogs.push_back(std::move(dialog));
    watch(caller);
    raw->applications->show();
}

void ChooserService::updateChoices(const std::string& caller, const std::string& id,
                                   const std::vector<std::string>& choices)
{
    for (const auto& dialog : m_dialogs) {
        if (dialog->caller == caller && dialog->id == id && dialog->applications) {
            dialog->applications->setApplications(launcher::applicationsById(choices));
            return;
        }
    }
}

bool ChooserService::isOpen(const std::string& caller, const std::string& id) const
{
    return std::any_of(m_dialogs.begin(), m_dialogs.end(), [&](const auto& dialog) {
        return dialog->caller == caller && dialog->id == id;
    });
}

void ChooserService::cancel(Dialog* dialog)
{
    if (dialog->chooser)
        dialog->chooser->cancel();
    else
        dialog->applications->cancel();
}

void ChooserService::close(const std::string& caller, const std::string& id)
{
    for (const auto& dialog : m_dialogs) {
        if (dialog->caller == caller && dialog->id == id) {
            cancel(dialog.get());
            return;
        }
    }
}

void ChooserService::finished(Dialog* dialog, const std::string& result)
{
    dialog->call->reply(result);
    auto it = std::find_if(m_dialogs.begin(), m_dialogs.end(),
                           [dialog](const auto& entry) { return entry.get() == dialog; });
    if (it == m_dialogs.end())
        return;
    const std::string caller = dialog->caller;
    // The dialog goes after the event that finished it.
    std::shared_ptr<Dialog> gone(std::move(*it));
    m_dialogs.erase(it);
    base::EventLoop::current()->post([gone] {});
    const bool others = std::any_of(m_dialogs.begin(), m_dialogs.end(),
                                    [&caller](const auto& entry) { return entry->caller == caller; });
    if (!others)
        m_callers.erase(caller);
}

// Nobody is left to read the result once the caller leaves the bus, so its dialogs go.
void ChooserService::watch(const std::string& caller)
{
    if (m_callers.contains(caller))
        return;
    m_callers[caller] = m_bus->watchName(caller, [this, caller, alive = m_alive](const std::string& owner) {
        if (!*alive || !owner.empty())
            return;
        base::EventLoop::current()->post([this, caller, alive] {
            if (!*alive)
                return;
            std::vector<Dialog*> dialogs;
            for (const auto& dialog : m_dialogs) {
                if (dialog->caller == caller)
                    dialogs.push_back(dialog.get());
            }
            for (Dialog* dialog : dialogs)
                cancel(dialog);
        });
    });
}

} // namespace fm
