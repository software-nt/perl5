/* Select one complete Perl runtime before entering its normal CRT startup. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "legacy-launcher-config.h"

static WCHAR module_path[MAX_PATH];
static DWORD directory_length;
static BOOL windows_9x;

static BOOL
windowed(void)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS *pe = (const IMAGE_NT_HEADERS *)((const char *)dos + dos->e_lfanew);
    return pe->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
}

static void
fail(const char *operation)
{
    DWORD error = GetLastError(), used = 0, written;
    const char *prefix = "Cannot start Perl: ";
    const char *suffix = " (Windows error 0x";
    const char *hex = "0123456789abcdef";
    char message[256];
    WCHAR wide[256];
    int shift;

    while (*prefix) message[used++] = *prefix++;
    while (*operation && used < 200) message[used++] = *operation++;
    while (*suffix) message[used++] = *suffix++;
    for (shift = 28; shift >= 0; shift -= 4)
        message[used++] = hex[(error >> shift) & 15];
    message[used++] = ')';
    message[used++] = '\r';
    message[used++] = '\n';
    message[used] = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, used, &written, NULL);
    if (windowed()) {
        if (windows_9x)
            MessageBoxA(NULL, message, "Perl", MB_OK | MB_ICONERROR);
        else if (MultiByteToWideChar(CP_ACP, 0, message, -1, wide, 256))
            MessageBoxW(NULL, wide, L"Perl", MB_OK | MB_ICONERROR);
    }
    ExitProcess(127);
}

static HMODULE
load_path(const WCHAR *path)
{
    char ansi[MAX_PATH];
    if (!windows_9x)
        return LoadLibraryW(path);
    if (!WideCharToMultiByte(CP_ACP, 0, path, -1, ansi, MAX_PATH, NULL, NULL))
        return NULL;
    return LoadLibraryA(ansi);
}

static HMODULE
local_library(const WCHAR *name)
{
    DWORD i = 0;
    while (name[i]) {
        if (directory_length + i + 1 >= MAX_PATH) {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return NULL;
        }
        module_path[directory_length + i] = name[i];
        i++;
    }
    module_path[directory_length + i] = 0;
    return load_path(module_path);
}

static HMODULE
system_library(const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    char ansi[MAX_PATH];
    UINT length;
    DWORD i = 0;
    if (windows_9x) {
        length = GetSystemDirectoryA(ansi, MAX_PATH);
        if (!length || length >= MAX_PATH)
            return NULL;
        if (!MultiByteToWideChar(CP_ACP, 0, ansi, -1, path, MAX_PATH))
            return NULL;
    }
    else {
        length = GetSystemDirectoryW(path, MAX_PATH);
        if (!length || length >= MAX_PATH)
            return NULL;
    }
    if (length + 1 >= MAX_PATH) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return NULL;
    }
    path[length++] = '\\';
    while (name[i]) {
        if (length + i + 1 >= MAX_PATH) {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return NULL;
        }
        path[length + i] = name[i];
        i++;
    }
    path[length + i] = 0;
    return load_path(path);
}

void __cdecl
PerlRuntimeEntry(void)
{
    DWORD version = GetVersion(), length, saved_mode;
    DWORD major = LOBYTE(LOWORD(version)), minor = HIBYTE(LOWORD(version));
    BOOL crtdll;
    HMODULE module;
    void (__cdecl *start)(void);
    char ansi[MAX_PATH];

    windows_9x = (version & 0x80000000UL) != 0;
    crtdll = !windows_9x && major == 3 && minor < 50;
    if (windows_9x) {
        length = GetModuleFileNameA(NULL, ansi, MAX_PATH);
        if (!length || length >= MAX_PATH)
            fail("executable path");
        if (!MultiByteToWideChar(CP_ACP, 0, ansi, -1, module_path, MAX_PATH))
            fail("executable path conversion");
        /* The byte and wide-character lengths can differ on a DBCS system. */
        for (length = 0; module_path[length]; length++) {}
    }
    else {
        length = GetModuleFileNameW(NULL, module_path, MAX_PATH);
        if (!length || length >= MAX_PATH)
            fail("executable path");
    }
    while (length && module_path[length - 1] != '\\' && module_path[length - 1] != '/')
        length--;
    if (!length) {
        SetLastError(ERROR_BAD_PATHNAME);
        fail("executable directory");
    }
    directory_length = length;
    saved_mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    SetErrorMode(saved_mode | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    /* Preload the system CRT by absolute path. An old private redistributable
     * must never replace an available native CRT on a newer Windows system. */
    module = system_library(crtdll ? L"crtdll.dll" : L"msvcrt.dll");
    if (!module && !crtdll && (windows_9x || major < 5)
        && GetLastError() == ERROR_MOD_NOT_FOUND)
        module = local_library(PERL_RUNTIME_ARCH_BASE L"-msvcrt\\msvcrt.dll");
    if (!module)
        fail("system C runtime");
#ifdef PERL_RUNTIME_GLOB
    module = local_library(crtdll ? PERL_RUNTIME_ARCH_BASE L"-crtdll\\perlglob-start.dll"
                                  : PERL_RUNTIME_ARCH_BASE L"-msvcrt\\perlglob-start.dll");
#else
    if (windows_9x && !local_library(PERL_RUNTIME_ARCH_BASE L"-msvcrt\\unicows.dll"))
        fail("Windows 9x Unicode support");
    module = local_library(crtdll ? PERL_RUNTIME_ARCH_BASE L"-crtdll\\PLWS32.dll"
                                  : PERL_RUNTIME_ARCH_BASE L"-msvcrt\\PLWS32.dll");
    if (!module)
        fail("socket bridge");
    module = local_library(crtdll ? PERL_RUNTIME_ARCH_BASE L"-crtdll\\" PERL_RUNTIME_CORE
                                  : PERL_RUNTIME_ARCH_BASE L"-msvcrt\\" PERL_RUNTIME_CORE);
    if (!module)
        fail("Perl core");
    module = local_library(crtdll ? PERL_RUNTIME_ARCH_BASE L"-crtdll\\perlexe-start.dll"
                                  : PERL_RUNTIME_ARCH_BASE L"-msvcrt\\perlexe-start.dll");
#endif
    if (!module)
        fail("executable startup");
    start = (void (__cdecl *)(void))GetProcAddress(module, "PerlExeStart");
    if (!start)
        fail("executable startup entry point");
    SetErrorMode(saved_mode);

    /* The selected module owns argv, environ, stdio, TLS, exception handlers
     * and exit processing. Its unchanged runperl.c main calls RunPerl. */
    start();
    SetLastError(ERROR_INVALID_FUNCTION);
    fail("executable startup returned");
}
