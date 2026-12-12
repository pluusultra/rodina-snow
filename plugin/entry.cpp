#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cwchar>
#include "ResourceStream.h"
#include "scripts.h"

namespace {
wchar_t modulePath[MAX_PATH];
constexpr DWORD legacySize = sizeof(legacy) - 1;
char previous[legacySize];

bool matchesLegacy(const wchar_t* path) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD read = 0;
    bool same = GetFileSize(file, nullptr) == legacySize &&
                ReadFile(file, previous, legacySize, &read, nullptr) &&
                read == legacySize && !memcmp(previous, legacy, legacySize);
    CloseHandle(file);
    return same;
}

// MoonLoader scans once at startup. Publish the bridge before returning to the
// loader. Never load other modules, run Lua or initialise D3D under loader lock.
void installBridge() {
    wchar_t target[MAX_PATH], temp[MAX_PATH], backup[MAX_PATH];
    wcscpy_s(target, modulePath);
    wchar_t* slash = wcsrchr(target, L'\\');
    if (!slash || slash - target > MAX_PATH - 55) return;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - target), L"moonloader\\RodinaSnow.lua");
    bool upgrade = GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES;
    if (upgrade && !matchesLegacy(target)) return;
    swprintf_s(temp, L"%s.asi-tmp", target);
    swprintf_s(backup, L"%s.1.6.bak", target);
    if (upgrade && GetFileAttributesW(backup) != INVALID_FILE_ATTRIBUTES) return;
    HANDLE out = CreateFileW(temp, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    bool ok = WriteFile(out, bridge, sizeof(bridge)-1, &written, nullptr) &&
              written == sizeof(bridge)-1;
    CloseHandle(out);
    if (ok && (upgrade ? ReplaceFileW(target, temp, backup, 0, nullptr, nullptr)
                       : MoveFileW(temp, target))) return;
    DeleteFileW(temp);
    OutputDebugStringW(L"RodinaSnow: failed to install MoonLoader bridge");
}
}

const wchar_t* resourceModulePath() { return modulePath; }

extern "C" __declspec(dllexport) const unsigned char* rs_zstd_license() { return license; }

extern "C" __declspec(dllexport) const char* rs_controller_v1() {
    return reinterpret_cast<const char*>(controller);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DWORD len = GetModuleFileNameW(self, modulePath, MAX_PATH);
        if (!len || len >= MAX_PATH) return FALSE;
        installBridge();
    }
    return TRUE;
}

