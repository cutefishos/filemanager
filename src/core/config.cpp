// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "core/config.h"

#include "base/paths.h"

#include <fstream>

namespace fm {

static std::string& overridden()
{
    static std::string path;
    return path;
}

std::string settingsFile()
{
    return overridden().empty() ? cutefish::base::paths::cutefishConfig("filemanager") : overridden();
}

void setSettingsFile(std::string path)
{
    overridden() = std::move(path);
}

static bool readIsCutefishSystem()
{
    for (const char* path : {"/etc/os-release", "/usr/lib/os-release"}) {
        std::ifstream file(path);
        if (!file)
            continue;
        std::string line;
        while (std::getline(file, line)) {
            if (line == "ID=cutefish" || line == "ID=\"cutefish\"" || line == "ID='cutefish'")
                return true;
        }
        return false;
    }
    return false;
}

static bool& cutefishSystem()
{
    static bool cutefish = readIsCutefishSystem();
    return cutefish;
}

bool isCutefishSystem()
{
    return cutefishSystem();
}

void setCutefishSystem(bool cutefish)
{
    cutefishSystem() = cutefish;
}

} // namespace fm
