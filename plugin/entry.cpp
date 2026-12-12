#include <windows.h>
#include "license.h"

static wchar_t modulePath[MAX_PATH];
const wchar_t* resourceModulePath() { return modulePath; }
extern "C" __declspec(dllexport) const unsigned char* rs_zstd_license() { return license; }
void attachSnow();

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DWORD n = GetModuleFileNameW(self,modulePath,MAX_PATH);
        if (!n || n >= MAX_PATH) return FALSE;
        attachSnow();
    }
    return TRUE;
}
