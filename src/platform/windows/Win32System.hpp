// SPDX-License-Identifier: MIT
#pragma once
#ifdef _WIN32

namespace ui::win32
{

// The Windows 10 or 11 build number (22000 and up is Windows 11), or 0 on an earlier Windows.
[[nodiscard]] unsigned long os_build();

// Whether this process runs elevated, as administrator.
[[nodiscard]] bool process_elevated();

} // namespace ui::win32

#endif // _WIN32
