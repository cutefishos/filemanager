// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "testutil.h"

#include "core/standardfolders.h"
#include "model/pathbarmodel.h"
#include "model/places.h"

#include "base/dbus.h"
#include "base/url.h"
#include "cutefish/files/volume_manager.h"
#include "ui/application.h"

#include <gtest/gtest.h>
#include <systemd/sd-bus.h>

#include <filesystem>
#include <optional>

using namespace cutefish;
using base::dbus::Connection;
using base::dbus::MethodCall;
using base::dbus::ObjectPath;
using base::dbus::Variant;
using base::dbus::VariantMap;
using fm::PlacesModel;
using fmtest::TemporaryDir;

extern ui::Application* s_app;

TEST(PlacesModelTest, FavoritesAddMoveRemoveAndPersist)
{
    TemporaryDir config;
    TemporaryDir folders;
    ASSERT_TRUE(config.isValid() && folders.isValid());
    const std::string settings = config.filePath("filemanager.conf");
    ASSERT_TRUE(fmtest::writeFile(settings, "[Sidebar]\nfavorites=\n"));
    std::filesystem::create_directories(folders.filePath("first"));
    std::filesystem::create_directories(folders.filePath("second"));
    const std::string first = cutefish::base::url::fromLocalFile(folders.filePath("first"));
    const std::string second = cutefish::base::url::fromLocalFile(folders.filePath("second"));

    const auto checkTrash = [](const PlacesModel& places) {
        const PlacesModel::Place& trash = places.at(places.favoriteCount());
        EXPECT_EQ(trash.url, "trash:///");
        EXPECT_TRUE(trash.category.empty());
        EXPECT_FALSE(trash.isDevice());
    };

    PlacesModel model(false, settings);
    EXPECT_EQ(model.favoriteCount(), 0);
    checkTrash(model);
    EXPECT_FALSE(model.canAddFavorites({}));
    EXPECT_FALSE(model.addFavorites({"https://example.com"}, 0));
    EXPECT_FALSE(model.addFavorites({first, cutefish::base::url::fromLocalFile(folders.filePath("missing"))}, 0));
    EXPECT_EQ(model.favoriteCount(), 0);
    EXPECT_TRUE(model.addFavorites({first, second}, 0));
    EXPECT_EQ(model.favoriteCount(), 2);
    checkTrash(model);
    // Already there: nothing is added twice.
    EXPECT_TRUE(model.addFavorites({first}, 0));
    EXPECT_EQ(model.favoriteCount(), 2);

    EXPECT_FALSE(model.moveFavorite(2, 0));
    EXPECT_FALSE(model.moveFavorite(0, 3));
    EXPECT_TRUE(model.moveFavorite(0, 2));
    EXPECT_EQ(model.at(0).url, second);
    EXPECT_TRUE(model.moveFavorite(1, 0));
    EXPECT_EQ(model.at(0).url, first);
    EXPECT_TRUE(model.moveFavorite(0, 1));
    model.removeFavorite(0);
    EXPECT_EQ(model.favoriteCount(), 1);
    // Removing a favourite leaves the folder alone.
    EXPECT_TRUE(std::filesystem::is_directory(folders.filePath("first")));

    {
        PlacesModel restored(false, settings);
        EXPECT_EQ(restored.favoriteCount(), 1);
        checkTrash(restored);
        EXPECT_EQ(restored.at(0).url, second);
    }
    model.removeFavorite(0);
    PlacesModel empty(false, settings);
    EXPECT_EQ(empty.favoriteCount(), 0);
    checkTrash(empty);
}

TEST(PlacesModelTest, TrashCrumbKeepsItsLocationBehindTheLabel)
{
    const auto crumbs = fm::pathCrumbs("trash:///");
    ASSERT_EQ(crumbs.size(), 1u);
    EXPECT_EQ(crumbs.front().name, "Trash");
    EXPECT_EQ(crumbs.front().path, "trash:///");
}

TEST(PlacesModelTest, PathCrumbsNameHomeAndStandardFolders)
{
    const std::string home = fm::homePath();
    const std::vector<fm::Crumb> crumbs = fm::pathCrumbs(cutefish::base::url::fromLocalFile(home + "/a/b"));
    ASSERT_GE(crumbs.size(), 3u);
    EXPECT_EQ(crumbs.front().name, "Home");
    EXPECT_EQ(crumbs[crumbs.size() - 2].name, "a");
    EXPECT_EQ(crumbs.back().name, "b");
    EXPECT_EQ(fm::standardFolderName(home), "Home");
    EXPECT_TRUE(fm::standardFolderName(home + "/surely-not-a-standard-folder").empty());
}

static const std::string kService = "org.freedesktop.UDisks2";
static const std::string kRoot = "/org/freedesktop/UDisks2";
static const std::string kStick = kRoot + "/block_devices/sdb1";
static const std::string kCleartext = kRoot + "/block_devices/dm_2d0";

static std::vector<uint8_t> pathBytes(const std::string& path)
{
    std::vector<uint8_t> bytes(path.begin(), path.end());
    bytes.push_back(0);
    return bytes;
}

static VariantMap mountPoints(const std::string& path)
{
    std::vector<std::vector<uint8_t>> points;
    if (!path.empty())
        points.push_back(pathBytes(path));
    return {{"MountPoints", Variant(points)}};
}

static int rowOf(const PlacesModel& places, const std::string& udi)
{
    for (int row = 0; row < places.count(); ++row) {
        if (places.at(row).udi == udi)
            return row;
    }
    return -1;
}

static int managedObjects(sd_bus_message* raw, void* data, sd_bus_error*)
{
    const base::dbus::Message message(raw);
    if (message.interface() != "org.freedesktop.DBus.ObjectManager" || message.member() != "GetManagedObjects")
        return 0;
    MethodCall call(message);
    call.reply(*static_cast<files::VolumeManager::Objects*>(data));
    return 1;
}

TEST(PlacesModelTest, EncryptedAndInternalDisks)
{
    base::EventLoop& loop = s_app->loop();
    Connection* client = Connection::session(&loop);
    std::unique_ptr<Connection> service = Connection::open(Connection::Bus::Session, &loop);
    ASSERT_TRUE(client && service && service->requestName(kService));

    files::VolumeManager::Objects objects;
    objects[ObjectPath{kRoot + "/drives/usb"}][kService + ".Drive"] = {{"Removable", Variant(true)}};
    objects[ObjectPath{kStick}][kService + ".Block"] = {{"Drive", Variant(ObjectPath{kRoot + "/drives/usb"})},
                                                        {"IdLabel", Variant(std::string("Stick"))}};
    objects[ObjectPath{kStick}][kService + ".Encrypted"] = {{"CleartextDevice", Variant(ObjectPath{"/"})}};
    const auto internal = [&objects](const std::string& name, const std::string& mountPoint) {
        const ObjectPath path{kRoot + "/block_devices/" + name};
        objects[path][kService + ".Block"] = {{"IdLabel", Variant(name)}, {"HintSystem", Variant(true)}};
        objects[path][kService + ".Filesystem"] = mountPoints(mountPoint);
    };
    internal("Windows", "");
    internal("Root", "/");
    internal("Boot", "/boot/efi");

    sd_bus_slot* managerSlot = nullptr;
    ASSERT_GE(sd_bus_add_object(service->bus(), &managerSlot, kRoot.c_str(), managedObjects, &objects), 0);
    base::dbus::Slot manager(managerSlot);

    base::dbus::Object encrypted(service.get(), kStick, kService + ".Encrypted");
    encrypted.addMethod("Unlock", "sa{sv}", "o", [&](MethodCall& call) {
        std::string passphrase;
        if (!call.read(passphrase) || passphrase != "secret") {
            call.replyError("org.freedesktop.UDisks2.Error.Failed",
                            "Error unlocking /dev/sdb1: Failed to activate device: Operation not permitted");
            return;
        }
        objects[ObjectPath{kCleartext}][kService + ".Block"] = {{"CryptoBackingDevice", Variant(ObjectPath{kStick})}};
        objects[ObjectPath{kCleartext}][kService + ".Filesystem"] = mountPoints("");
        objects[ObjectPath{kStick}][kService + ".Encrypted"]["CleartextDevice"] = Variant(ObjectPath{kCleartext});
        call.reply(ObjectPath{kCleartext});
    });
    base::dbus::Object cleartext(service.get(), kCleartext, kService + ".Filesystem");
    cleartext.addMethod("Mount", "a{sv}", "s", [&](MethodCall& call) {
        objects[ObjectPath{kCleartext}][kService + ".Filesystem"] = mountPoints("/media/Stick");
        call.reply(std::string("/media/Stick"));
    });
    std::optional<MethodCall> pendingUnmount;
    cleartext.addMethod("Unmount", "a{sv}", "", [&](MethodCall& call) {
        pendingUnmount = call;
        auto& filesystem = objects[ObjectPath{kCleartext}][kService + ".Filesystem"];
        filesystem = mountPoints("");
        service->emitSignal(kCleartext, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                            kService + ".Filesystem", filesystem, std::vector<std::string>());
    });
    std::optional<MethodCall> pendingLock;
    encrypted.addMethod("Lock", "a{sv}", "", [&](MethodCall& call) {
        if (!pendingLock) {
            pendingLock = call;
            return;
        }
        objects.erase(ObjectPath{kCleartext});
        objects[ObjectPath{kStick}][kService + ".Encrypted"]["CleartextDevice"] = Variant(ObjectPath{"/"});
        call.reply();
    });
    ASSERT_TRUE(encrypted.publish() && cleartext.publish());

    TemporaryDir config;
    PlacesModel places(true, config.filePath("filemanager.conf"), client);
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return rowOf(places, kStick) >= 0; }));

    const int stickRow = rowOf(places, kStick);
    const int windowsRow = rowOf(places, kRoot + "/block_devices/Windows");
    ASSERT_GE(windowsRow, 0);
    EXPECT_LT(stickRow, windowsRow);
    EXPECT_EQ(places.at(stickRow).category, "Locations");
    EXPECT_TRUE(places.at(stickRow).locked);
    EXPECT_TRUE(places.at(stickRow).setupNeeded());
    EXPECT_EQ(places.at(windowsRow).category, "Internal Drives");
    EXPECT_TRUE(places.at(windowsRow).setupNeeded());
    const int rootRow = rowOf(places, kRoot + "/block_devices/Root");
    ASSERT_GE(rootRow, 0);
    EXPECT_EQ(places.at(rootRow).category, "Internal Drives");
    EXPECT_EQ(places.at(rootRow).displayName(), "Computer");
    EXPECT_EQ(rowOf(places, kRoot + "/block_devices/Boot"), -1);

    std::vector<std::tuple<std::string, std::string>> asked;
    std::vector<std::tuple<std::string, bool>> unlockFailures;
    std::vector<std::string> opened, failed, unlocked;
    const base::Subscription s1 = places.passphraseRequested.connect(
            [&](std::string udi, std::string name) { asked.emplace_back(udi, name); });
    const base::Subscription s2 = places.deviceSetupDone.connect([&](std::string path) { opened.push_back(path); });
    const base::Subscription s3 =
            places.deviceOperationFailed.connect([&](std::string message) { failed.push_back(message); });
    const base::Subscription s4 = places.unlocked.connect([&](std::string udi) { unlocked.push_back(udi); });
    const base::Subscription s5 = places.unlockFailed.connect(
            [&](std::string udi, bool wrong) { unlockFailures.emplace_back(udi, wrong); });

    places.requestSetup(stickRow);
    ASSERT_EQ(asked.size(), 1u);
    EXPECT_EQ(asked.back(), std::make_tuple(kStick, std::string("Stick")));

    // A wrong passphrase is told to the dialog that sent it; nothing asks anew.
    places.answerPassphrase(kStick, "wrong");
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return unlockFailures.size() == 1; }));
    EXPECT_EQ(unlockFailures.back(), std::make_tuple(kStick, true));
    EXPECT_EQ(asked.size(), 1u);

    places.answerPassphrase(kStick, "secret");
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return opened.size() == 1; }));
    EXPECT_EQ(opened.back(), "/media/Stick");
    EXPECT_EQ(unlocked, std::vector<std::string>{kStick});
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return !places.at(rowOf(places, kStick)).locked; }));
    const PlacesModel::Place& stick = places.at(rowOf(places, kStick));
    EXPECT_FALSE(stick.setupNeeded());
    EXPECT_EQ(stick.path(), "/media/Stick");
    EXPECT_EQ(unlockFailures.size(), 1u);
    EXPECT_TRUE(failed.empty());

    // The last tab can close on the mount change before Unmount replies.
    int finished = 0;
    const auto subscription = places.teardownsFinished.connect([&] { ++finished; });
    places.requestTeardown(stickRow);
    ASSERT_TRUE(fmtest::runUntil(loop, [&] {
        return pendingUnmount && !places.at(stickRow).accessible;
    }));
    EXPECT_TRUE(places.teardownPending());
    EXPECT_EQ(finished, 0);
    pendingUnmount->reply();
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return pendingLock.has_value(); }));
    EXPECT_TRUE(places.teardownPending());
    pendingLock->replyError("org.freedesktop.UDisks2.Error.Failed", "Lock failed");
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return !failed.empty(); }));
    EXPECT_FALSE(places.teardownPending());
    EXPECT_EQ(finished, 1);
    EXPECT_FALSE(places.at(stickRow).locked);

    // Retry on the unmounted volume. Only Lock remains.
    places.requestTeardown(stickRow);
    ASSERT_TRUE(fmtest::runUntil(loop, [&] { return places.at(stickRow).locked; }));
    EXPECT_FALSE(places.teardownPending());
    EXPECT_EQ(finished, 2);
    places.requestSetup(stickRow);
    EXPECT_EQ(asked.size(), 2u);
    EXPECT_EQ(failed.size(), 1u);
}
