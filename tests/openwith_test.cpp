// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "app/chooserservice.h"
#include "dialogs/openwithdialog.h"

#include "base/dbus.h"
#include "base/json.h"
#include "ui/application.h"
#include "ui/label.h"
#include "ui/test_input.h"
#include "ui/window.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

using namespace cutefish;
using fmtest::runUntil;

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

static void clickLabel(ui::Window& window, const std::string& text)
{
    ui::Label* label = findLabel(window.contentView(), text);
    ASSERT_NE(label, nullptr) << text;
    ui::TestInput::click(window, label->mapToWindow({label->geometry().width / 2, label->geometry().height / 2}));
}

static std::vector<fm::launcher::Application> applications()
{
    return {{"org.example.Alpha", "Alpha", "alpha"}, {"org.example.Beta", "Beta", "beta"}};
}

TEST(OpenWithChooserTest, OpenAnswersTheCurrentApplication)
{
    fm::OpenWithDialog dialog(applications(), "org.example.Beta");
    std::vector<std::string> chosen;
    dialog.onChosen = [&chosen](const std::string& id, const std::string&) { chosen.push_back(id); };
    dialog.show();
    ASSERT_NE(dialog.window(), nullptr);
    dialog.window()->grab();
    EXPECT_EQ(findLabel(dialog.window()->contentView(), "Set as default"), nullptr);
    EXPECT_NE(findLabel(dialog.window()->contentView(), "Alpha"), nullptr);

    clickLabel(*dialog.window(), "Open");
    EXPECT_EQ(chosen, std::vector<std::string> {"org.example.Beta"});
    EXPECT_FALSE(dialog.isShown());
    dialog.cancel();
    EXPECT_EQ(chosen.size(), 1u);
}

TEST(OpenWithChooserTest, CancelAnswersNothingOnce)
{
    fm::OpenWithDialog dialog(applications(), {});
    std::vector<std::string> chosen;
    dialog.onChosen = [&chosen](const std::string& id, const std::string&) { chosen.push_back(id); };
    dialog.show();
    dialog.window()->grab();
    clickLabel(*dialog.window(), "Cancel");
    EXPECT_EQ(chosen, std::vector<std::string> {std::string()});
    dialog.cancel();
    EXPECT_EQ(chosen.size(), 1u);
}

TEST(OpenWithChooserTest, UpdatedApplicationsKeepTheCurrentOne)
{
    fm::OpenWithDialog dialog(applications(), "org.example.Beta");
    std::vector<std::string> chosen;
    dialog.onChosen = [&chosen](const std::string& id, const std::string&) { chosen.push_back(id); };
    dialog.show();
    dialog.setApplications({{"org.example.Gamma", "Gamma", "gamma"}, {"org.example.Beta", "Beta", "beta"}});
    dialog.window()->grab();
    EXPECT_EQ(findLabel(dialog.window()->contentView(), "Alpha"), nullptr);
    EXPECT_NE(findLabel(dialog.window()->contentView(), "Gamma"), nullptr);
    clickLabel(*dialog.window(), "Open");
    EXPECT_EQ(chosen, std::vector<std::string> {"org.example.Beta"});
}

// The portal's side of org.cutefish.FileChooser's application chooser.
class ApplicationChooserServiceTest : public ::testing::Test
{
protected:
    void choose(const std::string& id, const std::string& request)
    {
        base::dbus::Message message = client->newMethodCall(service->uniqueName(), "/org/cutefish/FileChooser",
                                                           "org.cutefish.FileChooser", "ChooseApplication");
        message.append(id, request);
        pending = client->callAsync(message, [this](const base::dbus::Reply& reply) { replies.push_back(reply); });
    }

    void send(const std::string& method, const std::string& id)
    {
        base::dbus::Message message = client->newMethodCall(service->uniqueName(), "/org/cutefish/FileChooser",
                                                           "org.cutefish.FileChooser", method);
        message.append(id);
        client->send(message);
    }

    std::unique_ptr<base::dbus::Connection> service
            = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &s_app->loop());
    std::unique_ptr<base::dbus::Connection> client
            = base::dbus::Connection::open(base::dbus::Connection::Bus::Session, &s_app->loop());
    fm::ChooserService chooser {service.get()};
    base::dbus::PendingCall pending;
    std::vector<base::dbus::Reply> replies;
};

TEST_F(ApplicationChooserServiceTest, CloseAnswersCancelled)
{
    choose("/request/1", R"({"choices": ["org.example.Missing"], "last_choice": ""})");
    ASSERT_TRUE(runUntil(s_app->loop(), [&] { return chooser.hasDialogs(); }));
    send("Close", "/request/1");
    ASSERT_TRUE(runUntil(s_app->loop(), [&] { return !replies.empty(); }));
    const std::optional<std::string> result = replies[0].value<std::string>();
    ASSERT_TRUE(result) << replies[0].error().message;
    const base::json::Value answer = *base::json::Value::parse(*result);
    EXPECT_EQ(answer["response"].toInt(), 1);
    EXPECT_FALSE(answer["choice"].isString());
    EXPECT_FALSE(chooser.hasDialogs());
}

TEST_F(ApplicationChooserServiceTest, RequestsWithoutChoicesAreRefused)
{
    choose("/request/2", R"({"last_choice": "org.example.Alpha"})");
    ASSERT_TRUE(runUntil(s_app->loop(), [&] { return !replies.empty(); }));
    EXPECT_TRUE(replies[0].isError());
    EXPECT_FALSE(chooser.hasDialogs());
}
