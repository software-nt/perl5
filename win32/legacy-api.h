#ifndef PERL_WIN32_LEGACY_API_H
#define PERL_WIN32_LEGACY_API_H

#include <windows.h>
#include <tlhelp32.h>

#ifdef __cplusplus
extern "C" {
#endif
BOOLEAN NTAPI PerlLegacyRandom(PVOID, ULONG);
BOOL WINAPI PerlLegacyGetModuleHandleExA(DWORD, LPCSTR, HMODULE *);
BOOL WINAPI PerlLegacyCreateHardLinkW(LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES);
BOOL WINAPI PerlLegacyMoveFileExA(LPCSTR, LPCSTR, DWORD);
HANDLE WINAPI PerlLegacySnapshot(DWORD, DWORD);
BOOL WINAPI PerlLegacyProcessFirst(HANDLE, LPPROCESSENTRY32);
BOOL WINAPI PerlLegacyProcessNext(HANDLE, LPPROCESSENTRY32);
HANDLE WINAPI PerlLegacyOpenProcess(DWORD, BOOL, DWORD);
BOOL WINAPI PerlLegacyPostThreadMessageA(DWORD, UINT, WPARAM, LPARAM);
int WINAPI PerlLegacyWideCharToMultiByte(UINT, DWORD, LPCWSTR, int, LPSTR, int, LPCSTR, LPBOOL);
int PerlLegacyOpenOsfhandle(intptr_t, int);
#ifdef __cplusplus
}
#endif

#define GetModuleHandleExA PerlLegacyGetModuleHandleExA
#define CreateHardLinkW PerlLegacyCreateHardLinkW
#define MoveFileExA PerlLegacyMoveFileExA
#define CreateToolhelp32Snapshot PerlLegacySnapshot
#define Process32First PerlLegacyProcessFirst
#define Process32Next PerlLegacyProcessNext
#define OpenProcess PerlLegacyOpenProcess
#define PostThreadMessageA PerlLegacyPostThreadMessageA
#define WideCharToMultiByte PerlLegacyWideCharToMultiByte
static DWORD PerlLegacyNormalizeId(DWORD id)
{
    return (GetVersion() & 0x80000000UL) && (LONG)id < 0 ? 0UL - id : id;
}
#endif
