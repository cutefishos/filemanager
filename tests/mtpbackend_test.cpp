// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "mtpbackend.h"

#include <gtest/gtest.h>
#include <libmtp.h>

#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace {

struct File
{
    std::string name;
    std::string contents;
};

std::map<uint32_t, File> files;
constexpr const char *staging = ".cutefish-copy-11112222333344445555666677778888";
bool canRename;
bool rejectUpload;
uint32_t protectedId;
int uploads;

class MtpBackendTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        files = {{1, {"old", "original"}}, {2, {"new", "replacement"}}};
        canRename = true;
        rejectUpload = false;
        protectedId = 0;
        uploads = 0;
        ASSERT_EQ(backend.connect({}).status, ConnectResult::Connected);
    }

    MtpBackend backend {1, 2};
};

} // namespace

LIBMTP_error_number_t LIBMTP_Detect_Raw_Devices(LIBMTP_raw_device_t **devices, int *count)
{
    *devices = static_cast<LIBMTP_raw_device_t *>(calloc(1, sizeof(LIBMTP_raw_device_t)));
    (*devices)->bus_location = 1;
    (*devices)->devnum = 2;
    *count = 1;
    return LIBMTP_ERROR_NONE;
}

LIBMTP_mtpdevice_t *LIBMTP_Open_Raw_Device_Uncached(LIBMTP_raw_device_t *)
{
    static LIBMTP_mtpdevice_t device {};
    static LIBMTP_devicestorage_t storage {};
    static char name[] = "Storage";
    storage.id = 123;
    storage.StorageDescription = name;
    device.storage = &storage;
    return &device;
}

void LIBMTP_Release_Device(LIBMTP_mtpdevice_t *)
{
}

int LIBMTP_Get_Storage(LIBMTP_mtpdevice_t *, int)
{
    return 0;
}

int LIBMTP_Check_Capability(LIBMTP_mtpdevice_t *, LIBMTP_devicecap_t)
{
    return 0;
}

LIBMTP_file_t *LIBMTP_Get_Files_And_Folders(LIBMTP_mtpdevice_t *, uint32_t storage, uint32_t parent)
{
    LIBMTP_file_t *head = nullptr;
    for (const auto &[id, file] : files) {
        if (files.count(4) && ((id == 2) != (parent == 4)))
            continue;
        auto *entry = LIBMTP_new_file_t();
        if (id == 4)
            entry->filetype = LIBMTP_FILETYPE_FOLDER;
        entry->filename = strdup(file.name.c_str());
        entry->storage_id = storage;
        entry->item_id = id;
        entry->filesize = file.contents.size();
        entry->next = head;
        head = entry;
    }
    return head;
}

LIBMTP_file_t *LIBMTP_Get_Filemetadata(LIBMTP_mtpdevice_t *, uint32_t)
{
    return nullptr;
}

int LIBMTP_Set_File_Name(LIBMTP_mtpdevice_t *, LIBMTP_file_t *file, const char *name)
{
    if (!canRename)
        return -1;
    files.at(file->item_id).name = name;
    return 0;
}

int LIBMTP_Set_Object_String(LIBMTP_mtpdevice_t *, uint32_t id, LIBMTP_property_t property, const char *value)
{
    EXPECT_EQ(LIBMTP_PROPERTY_ObjectFileName, property);
    files.at(id).name = value;
    return 0;
}

int LIBMTP_Delete_Object(LIBMTP_mtpdevice_t *, uint32_t id)
{
    return id != protectedId && files.erase(id) ? 0 : -1;
}

int LIBMTP_Get_File_To_File_Descriptor(LIBMTP_mtpdevice_t *, uint32_t id, int fd, LIBMTP_progressfunc_t, const void *)
{
    const auto &data = files.at(id).contents;
    return ::write(fd, data.data(), data.size()) == ssize_t(data.size()) ? 0 : -1;
}

int LIBMTP_Send_File_From_File_Descriptor(LIBMTP_mtpdevice_t *, int fd, LIBMTP_file_t *file,
                                          LIBMTP_progressfunc_t, const void *)
{
    ++uploads;
    EXPECT_EQ(0u, file->parent_id);
    EXPECT_EQ(123u, file->storage_id);
    if (rejectUpload)
        return -1;

    std::string data(file->filesize, '\0');
    if (::read(fd, data.data(), data.size()) != ssize_t(data.size()))
        return -1;
    file->item_id = 3;
    files.emplace(3, File {file->filename, data});
    return 0;
}

TEST_F(MtpBackendTest, RenameWorksWithoutFreshMetadata)
{
    EXPECT_EQ(0, backend.rename("/Storage/new", "/Storage/final", 0));
    EXPECT_EQ("final", files.at(2).name);
}

TEST_F(MtpBackendTest, ReplacingOnADeviceWithoutRenameUploadsTheFinalName)
{
    canRename = false;
    files.at(2).name = staging;
    EXPECT_EQ(0, backend.rename(std::string("/Storage/") + staging, "/Storage/old", 0));
    ASSERT_EQ(1u, files.size());
    EXPECT_EQ("old", files.at(3).name);
    EXPECT_EQ("replacement", files.at(3).contents);
}

TEST_F(MtpBackendTest, AProtectedDestinationLeavesBothNamesIntact)
{
    protectedId = 1;
    files.at(2).name = staging;
    for (bool rename : {true, false}) {
        canRename = rename;
        EXPECT_EQ(-EIO, backend.rename(std::string("/Storage/") + staging, "/Storage/old", 0));
        ASSERT_EQ(2u, files.size());
        EXPECT_EQ("old", files.at(1).name);
        EXPECT_EQ(staging, files.at(2).name);
    }
}

TEST_F(MtpBackendTest, AnOrdinaryMoveCannotReplaceTheTargetBeforeRemovingAProtectedSource)
{
    canRename = false;
    protectedId = 2;
    EXPECT_EQ(-EXDEV, backend.rename("/Storage/new", "/Storage/old", 0));
    EXPECT_EQ("original", files.at(1).contents);
    EXPECT_EQ("replacement", files.at(2).contents);
    EXPECT_EQ(0, uploads);
}

TEST_F(MtpBackendTest, MergingAStagedFolderReplacesAnOverlappingFile)
{
    files.emplace(4, File {staging, {}});
    files.at(2).name = "old";
    EXPECT_EQ(0, backend.rename(std::string("/Storage/") + staging + "/old", "/Storage/old", 0));
    EXPECT_EQ("replacement", files.at(3).contents);
    EXPECT_FALSE(files.count(1));
    EXPECT_FALSE(files.count(2));
}

TEST_F(MtpBackendTest, AFailedFlushIsNotRetriedOnRelease)
{
    rejectUpload = true;
    uint64_t handle = 0;
    ASSERT_EQ(0, backend.open("/Storage/upload", O_WRONLY | O_CREAT | O_EXCL, 0600, &handle));
    ASSERT_EQ(3, backend.write(handle, "abc", 3, 0));
    EXPECT_EQ(-EIO, backend.flush(handle));
    EXPECT_EQ(-EIO, backend.release(handle));
    EXPECT_EQ(1, uploads);
}
