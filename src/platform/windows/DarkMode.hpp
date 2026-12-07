// SPDX-License-Identifier: MIT
#pragma once
#ifdef _WIN32

namespace ui::win32
{

// Returns false when this Windows has no immersive app mode. Only the next menu picks the
// change up. UI thread only: the applied-mode cache is an unsynchronized static.
bool set_app_dark_mode(bool dark);

} // namespace ui::win32

#endif // _WIN32
