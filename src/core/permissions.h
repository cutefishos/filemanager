// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <sys/types.h>

namespace fm::permissions {

// What one class of users (owner, group, everyone else) may do with an item.
// A folder's levels include searching it; a file's leave running it to its
// executable flag.
enum class Access {
    ReadWrite,
    ReadOnly,
    None,
    // Bits no level describes, such as write without read.
    Custom,
};

enum class Who {
    Owner,
    Group,
    Others,
};

Access access(mode_t mode, Who who, bool isDir);

// mode with who's bits set to access; the special bits and the other classes
// stay. A file keeps who's execute bit while it is executable and who may read.
mode_t withAccess(mode_t mode, Who who, Access access, bool isDir);

bool isExecutable(mode_t mode);

// An executable file may be run by each class that may read it.
mode_t withExecutable(mode_t mode, bool executable);

} // namespace fm::permissions
