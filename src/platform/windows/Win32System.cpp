// SPDX-License-Identifier: MIT
#ifdef _WIN32

#include "Win32System.hpp"

#include "ProcAddress.hpp"

#include <windows.h>

namespace ui::win32
{
namespace
{
using RtlGetNtVersionNumbersFn = void(WINAPI*)(DWORD*, DWORD*, DWORD*);
} // namespace

// GetVersionExW lies without a compatibility manifest; ntdll's RtlGetNtVersionNumbers does not.
// Undocumented but exported since XP; a wrong answer costs a light menu and the older Fluent.
unsigned long os_build()
{
    static const DWORD build = []
    {
        DWORD         major = 0, minor = 0, raw = 0;
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll)
        {
            return DWORD{0};
        }
        const auto fn = proc_address<RtlGetNtVersionNumbersFn>(ntdll, "RtlGetNtVersionNumbers");
        if (!fn)
        {
            return DWORD{0};
        }
        fn(&major, &minor, &raw);
        return major == 10 ? (raw & 0x0FFFFFFFu) : DWORD{0}; // the high nibble is a checked-build flag
    }();
    return build;
}

bool process_elevated()
{
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE)
    {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD           size = 0;
    const bool elevated  = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != FALSE &&
                           elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

} // namespace ui::win32

#endif // _WIN32
