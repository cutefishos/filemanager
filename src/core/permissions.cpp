// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/permissions.h"

#include <sys/stat.h>

namespace fm::permissions {

static int shift(Who who)
{
    switch (who) {
    case Who::Owner:
        return 6;
    case Who::Group:
        return 3;
    case Who::Others:
        break;
    }
    return 0;
}

Access access(mode_t mode, Who who, bool isDir)
{
    const mode_t bits = (mode >> shift(who)) & 07;
    // A file's execute bit is its executable flag's, not part of the level.
    const mode_t level = isDir ? bits : (bits & 06);
    if (level == (isDir ? 07 : 06))
        return Access::ReadWrite;
    if (level == (isDir ? 05 : 04))
        return Access::ReadOnly;
    if (level == 0)
        return Access::None;
    return Access::Custom;
}

mode_t withAccess(mode_t mode, Who who, Access access, bool isDir)
{
    mode_t bits = 0;
    switch (access) {
    case Access::ReadWrite:
        bits = isDir ? 07 : 06;
        break;
    case Access::ReadOnly:
        bits = isDir ? 05 : 04;
        break;
    case Access::None:
    case Access::Custom:
        break;
    }
    if (access == Access::Custom)
        return mode;
    if (!isDir && isExecutable(mode) && (bits & 04))
        bits |= 01;
    const int s = shift(who);
    return (mode & ~(mode_t(07) << s)) | (bits << s);
}

bool isExecutable(mode_t mode)
{
    return (mode & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0;
}

mode_t withExecutable(mode_t mode, bool executable)
{
    mode &= ~mode_t(S_IXUSR | S_IXGRP | S_IXOTH);
    if (!executable)
        return mode;
    // The execute bit of each class sits two below its read bit.
    return mode | ((mode & (S_IRUSR | S_IRGRP | S_IROTH)) >> 2);
}

} // namespace fm::permissions
