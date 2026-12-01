// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/permissions.h"

#include <gtest/gtest.h>

using namespace fm::permissions;

TEST(PermissionsTest, ReadsFileLevelsApartFromExecute)
{
    EXPECT_EQ(access(0644, Who::Owner, false), Access::ReadWrite);
    EXPECT_EQ(access(0644, Who::Group, false), Access::ReadOnly);
    EXPECT_EQ(access(0640, Who::Others, false), Access::None);
    EXPECT_EQ(access(0755, Who::Owner, false), Access::ReadWrite);
    EXPECT_EQ(access(0755, Who::Others, false), Access::ReadOnly);
    EXPECT_EQ(access(0220, Who::Owner, false), Access::Custom);
}

TEST(PermissionsTest, ReadsFolderLevelsWithSearch)
{
    EXPECT_EQ(access(0755, Who::Owner, true), Access::ReadWrite);
    EXPECT_EQ(access(0755, Who::Group, true), Access::ReadOnly);
    EXPECT_EQ(access(0700, Who::Others, true), Access::None);
    // Readable but not searchable, and a drop box.
    EXPECT_EQ(access(0744, Who::Group, true), Access::Custom);
    EXPECT_EQ(access(01733, Who::Others, true), Access::Custom);
}

TEST(PermissionsTest, SetsOneClassAndKeepsTheRest)
{
    EXPECT_EQ(withAccess(0644, Who::Group, Access::ReadWrite, false), mode_t(0664));
    EXPECT_EQ(withAccess(0644, Who::Others, Access::None, false), mode_t(0640));
    EXPECT_EQ(withAccess(0700, Who::Others, Access::ReadOnly, true), mode_t(0705));
    EXPECT_EQ(withAccess(01777, Who::Others, Access::ReadOnly, true), mode_t(01775));
    EXPECT_EQ(withAccess(04755, Who::Group, Access::None, false), mode_t(04705));
    EXPECT_EQ(withAccess(0644, Who::Owner, Access::Custom, false), mode_t(0644));
}

TEST(PermissionsTest, ExecutableFilesRunForWhoeverMayRead)
{
    EXPECT_EQ(withAccess(0750, Who::Others, Access::ReadOnly, false), mode_t(0755));
    EXPECT_EQ(withAccess(0755, Who::Group, Access::None, false), mode_t(0705));
    EXPECT_EQ(withAccess(0644, Who::Others, Access::ReadWrite, false), mode_t(0646));

    EXPECT_FALSE(isExecutable(0644));
    EXPECT_TRUE(isExecutable(0744));
    EXPECT_EQ(withExecutable(0644, true), mode_t(0755));
    EXPECT_EQ(withExecutable(0640, true), mode_t(0750));
    EXPECT_EQ(withExecutable(0755, false), mode_t(0644));
    EXPECT_EQ(withExecutable(04755, false), mode_t(04644));
}
