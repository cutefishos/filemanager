// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "core/common.h"
#include "ui/drag.h"

#include <memory>

namespace fm {

class Drop : public std::enable_shared_from_this<Drop>
{
public:
    using LocalCopy = std::function<void(const std::vector<std::string>& urls)>;
    using Placement = std::function<void(const std::string& name)>;

    static bool accepts(const ui::DropOffer& offer);
    static std::shared_ptr<Drop> read(ui::DropOffer& offer);

    bool local() const;
    bool canSave(const std::string& target) const;
    void save(ui::DropOffer& offer, const std::string& target, LocalCopy copy, Placement placed = {});

    std::vector<std::string> urls;
    uint32_t actions = ui::NoAction;

private:
    std::string m_imageType;
    bool m_pending = false;
    std::function<void(const Drop&)> m_ready;
};

} // namespace fm
