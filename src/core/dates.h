// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cstdint>
#include <string>

namespace fm::dates {

// "Now", "5 minutes ago", … up to ten days, then the short date and time.
std::string friendlyTime(int64_t milliseconds);
// "Today at 9:41", "Yesterday at 9:41", else the short date and time; empty
// for no time.
std::string columnTime(int64_t milliseconds);
// "Tuesday, July 21, 2026 at 11:00 AM" in the system locale; empty for no time.
std::string detailTime(int64_t milliseconds);

} // namespace fm::dates
