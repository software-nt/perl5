/* CRT startup is deferred until PerlExeStart. Deliver only the TLS callbacks
 * required by the compatibility runtime while the DLL remains loaded. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

extern void WINAPI __mingw_legacy_tls_callback(HANDLE, DWORD, LPVOID);

BOOL WINAPI
PerlExeDllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)instance;
    const IMAGE_NT_HEADERS *pe = (const IMAGE_NT_HEADERS *)((const char *)instance + dos->e_lfanew);

    /* Modules that use native TLS already receive these calls from Windows.
     * Others have no TLS directory, so explicitly deliver the callbacks. */
    if (!pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS].VirtualAddress)
        __mingw_legacy_tls_callback(instance, reason, reserved);
    return TRUE;
}
