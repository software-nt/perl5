/* Experimental NT3.1 adapters. Native APIs remain preferred elsewhere. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <string.h>
#include <limits.h>

static FARPROC kernel(const char *name)
{
    return GetProcAddress(GetModuleHandleA("kernel32.dll"),name);
}

static BOOL nt_error(LONG status)
{
    typedef ULONG (WINAPI *fn)(LONG);
    fn convert=(fn)GetProcAddress(GetModuleHandleA("ntdll.dll"),"RtlNtStatusToDosError");
    SetLastError(convert ? convert(status) : ERROR_CALL_NOT_IMPLEMENTED);
    return FALSE;
}

BOOL WINAPI PerlNT31Version(LPOSVERSIONINFOA info)
{
    typedef BOOL (WINAPI *fn)(LPOSVERSIONINFOA);
    fn native=(fn)kernel("GetVersionExA");
    DWORD version=GetVersion();
    if (native) return native(info);
    if (!info || info->dwOSVersionInfoSize!=sizeof(*info)) {
        SetLastError(ERROR_INVALID_PARAMETER);return FALSE;
    }
    info->dwMajorVersion=LOBYTE(LOWORD(version));
    info->dwMinorVersion=HIBYTE(LOWORD(version));
    info->dwBuildNumber=HIWORD(version);
    info->dwPlatformId=VER_PLATFORM_WIN32_NT;
    info->szCSDVersion[0]=0;
    return TRUE;
}

void WINAPI PerlNT31FileTime(LPFILETIME output)
{
    typedef void (WINAPI *fn)(LPFILETIME);
    fn native=(fn)kernel("GetSystemTimeAsFileTime");
    SYSTEMTIME time;
    if (native) {native(output);return;}
    GetSystemTime(&time);
    SystemTimeToFileTime(&time,output);
}

BOOL WINAPI PerlNT31Affinity(HANDLE process,PDWORD_PTR mask,PDWORD_PTR system)
{
    typedef BOOL (WINAPI *fn)(HANDLE,PDWORD_PTR,PDWORD_PTR);
    typedef LONG (WINAPI *query_fn)(HANDLE,ULONG,PVOID,ULONG,PULONG);
    struct {LONG status;PVOID peb;ULONG_PTR affinity;LONG priority;ULONG_PTR process,parent;} info;
    fn native=(fn)kernel("GetProcessAffinityMask");
    query_fn query=(query_fn)GetProcAddress(GetModuleHandleA("ntdll.dll"),"NtQueryInformationProcess");
    SYSTEM_INFO machine;
    LONG status;
    if (native) return native(process,mask,system);
    if (!mask || !system) {SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}
    if (!query) {SetLastError(ERROR_CALL_NOT_IMPLEMENTED);return FALSE;}
    status=query(process,0,&info,sizeof(info),NULL);
    if (status<0) return nt_error(status);
    GetSystemInfo(&machine);
    *mask=info.affinity;*system=machine.dwActiveProcessorMask;
    return TRUE;
}

LPCH WINAPI PerlNT31EnvironmentA(void)
{
    typedef LPCH (WINAPI *fn)(void);
    fn native=(fn)kernel("GetEnvironmentStringsA");
    fn old=(fn)kernel("GetEnvironmentStrings");
    LPCH input,output;
    size_t length=0;
    if (native && kernel("FreeEnvironmentStringsA")) return native();
    if (!old || !(input=old())) return NULL;
    while (input[length] || input[length+1]) length++;
    length+=2;
    output=HeapAlloc(GetProcessHeap(),0,length);
    if (!output) {SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;}
    memcpy(output,input,length);
    return output;
}

BOOL WINAPI PerlNT31FreeEnvironmentA(LPCH environment)
{
    typedef BOOL (WINAPI *fn)(LPCH);
    fn native=(fn)kernel("FreeEnvironmentStringsA");
    return native ? native(environment) : HeapFree(GetProcessHeap(),0,environment);
}

LPWCH WINAPI PerlNT31EnvironmentW(void)
{
    typedef LPWCH (WINAPI *fn)(void);
    fn native=(fn)kernel("GetEnvironmentStringsW");
    LPCH input;
    LPWCH output;
    size_t length=0;
    int count;
    if (native) return native();
    input=PerlNT31EnvironmentA();
    if (!input) return NULL;
    while (input[length] || input[length+1]) length++;
    length+=2;
    if (length>INT_MAX) {PerlNT31FreeEnvironmentA(input);SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;}
    count=MultiByteToWideChar(CP_ACP,0,input,(int)length,NULL,0);
    output=count ? HeapAlloc(GetProcessHeap(),0,count*sizeof(WCHAR)) : NULL;
    if (!output) {PerlNT31FreeEnvironmentA(input);SetLastError(ERROR_NOT_ENOUGH_MEMORY);return NULL;}
    if (!MultiByteToWideChar(CP_ACP,0,input,(int)length,output,count)) {
        DWORD error=GetLastError();
        HeapFree(GetProcessHeap(),0,output);PerlNT31FreeEnvironmentA(input);
        SetLastError(error);return NULL;
    }
    PerlNT31FreeEnvironmentA(input);
    return output;
}

BOOL WINAPI PerlNT31FreeEnvironmentW(LPWCH environment)
{
    typedef BOOL (WINAPI *fn)(LPWCH);
    fn native=(fn)kernel("FreeEnvironmentStringsW");
    return native ? native(environment) : HeapFree(GetProcessHeap(),0,environment);
}

/* The only Perl caller uses short names for the 9x rename fallback. */
DWORD WINAPI PerlNT31ShortPath(LPCSTR input,LPSTR output,DWORD size)
{
    typedef DWORD (WINAPI *fn)(LPCSTR,LPSTR,DWORD);
    fn native=(fn)kernel("GetShortPathNameA");
    if (native) return native(input,output,size);
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);return 0;
}

BOOL WINAPI PerlNT31SetHandle(HANDLE handle,DWORD mask,DWORD flags)
{
    typedef BOOL (WINAPI *fn)(HANDLE,DWORD,DWORD);
    fn native=(fn)kernel("SetHandleInformation");
    if (native) return native(handle,mask,flags);
    /* NT3.1 pipes use DuplicateHandle instead of mutating handle flags. */
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);return FALSE;
}

BOOL WINAPI PerlNT31GetHandle(HANDLE handle,LPDWORD flags)
{
    typedef BOOL (WINAPI *fn)(HANDLE,LPDWORD);
    typedef LONG (WINAPI *query_fn)(HANDLE,ULONG,PVOID,ULONG,PULONG);
    fn native=(fn)kernel("GetHandleInformation");
    query_fn query=(query_fn)GetProcAddress(GetModuleHandleA("ntdll.dll"),"NtQueryObject");
    struct {ULONG attributes,access,handles,pointers;ULONG reserved[10];} info;
    LONG status;
    if (native) return native(handle,flags);
    if (!flags) {SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}
    if (!query) {SetLastError(ERROR_CALL_NOT_IMPLEMENTED);return FALSE;}
    status=query(handle,0,&info,sizeof(info),NULL);
    if (status<0) return nt_error(status);
    *flags=((info.attributes&2) ? HANDLE_FLAG_INHERIT : 0)
        | ((info.attributes&1) ? HANDLE_FLAG_PROTECT_FROM_CLOSE : 0);
    return TRUE;
}

#define ALIAS(name,bytes,implementation) \
    __asm__(".globl _" #name "@" #bytes "\n.set _" #name "@" #bytes ",_" #implementation "@" #bytes); \
    __typeof__(implementation) *import_##name __asm__("__imp__" #name "@" #bytes)=implementation
ALIAS(GetVersionExA,4,PerlNT31Version);
ALIAS(GetSystemTimeAsFileTime,4,PerlNT31FileTime);
ALIAS(GetProcessAffinityMask,12,PerlNT31Affinity);
ALIAS(GetEnvironmentStringsA,0,PerlNT31EnvironmentA);
ALIAS(GetEnvironmentStrings,0,PerlNT31EnvironmentA);
ALIAS(GetEnvironmentStringsW,0,PerlNT31EnvironmentW);
ALIAS(FreeEnvironmentStringsA,4,PerlNT31FreeEnvironmentA);
ALIAS(FreeEnvironmentStringsW,4,PerlNT31FreeEnvironmentW);
ALIAS(GetShortPathNameA,12,PerlNT31ShortPath);
ALIAS(SetHandleInformation,12,PerlNT31SetHandle);
ALIAS(GetHandleInformation,8,PerlNT31GetHandle);
