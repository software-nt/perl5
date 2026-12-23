/* Optional Windows libraries must not prevent unrelated Win32 methods loading. */
static void
legacy_release_module(pTHX_ void *module)
{
    DWORD error = GetLastError();
    PERL_UNUSED_CONTEXT;
    FreeLibrary((HMODULE)module);
    SetLastError(error);
}

static HRESULT WINAPI
legacy_SHGetFolderPathW(HWND window, int folder, HANDLE token, DWORD flags, LPWSTR path)
{
    HMODULE module = LoadLibraryA("shell32.dll");
    __typeof__(&SHGetFolderPathW) function = module ? (__typeof__(&SHGetFolderPathW))GetProcAddress(module, "SHGetFolderPathW") : NULL;
    HRESULT result = function ? function(window, folder, token, flags, path) : E_NOTIMPL;
    if (module) FreeLibrary(module);
    return result;
}

static BOOL WINAPI
legacy_SHGetSpecialFolderPathW(HWND window, LPWSTR path, int folder, BOOL create)
{
    HMODULE module = LoadLibraryA("shell32.dll");
    __typeof__(&SHGetSpecialFolderPathW) function = module ? (__typeof__(&SHGetSpecialFolderPathW))GetProcAddress(module, "SHGetSpecialFolderPathW") : NULL;
    BOOL result = function ? function(window, path, folder, create) : FALSE;
    DWORD error = function ? GetLastError() : ERROR_CALL_NOT_IMPLEMENTED;
    if (module) FreeLibrary(module);
    SetLastError(error);
    return result;
}
#define PERL_OPTIONAL(name) legacy_##name

#ifdef PERL_WINDOWS_NT31
static FARPROC
legacy_ole(const char *name)
{
    static PVOID volatile cached;
    HMODULE module = (HMODULE)InterlockedCompareExchangePointer(&cached, NULL, NULL);
    if (!module) {
        char path[MAX_PATH];
        UINT length = GetSystemDirectoryA(path, MAX_PATH);
        HMODULE previous;
        if (length && length + sizeof("\\ole32.dll") <= MAX_PATH) {
            memcpy(path + length, "\\ole32.dll", sizeof("\\ole32.dll"));
            module = LoadLibraryA(path);
        }
        if (!module) module = (HMODULE)-1;
        previous = (HMODULE)InterlockedCompareExchangePointer(&cached, module, NULL);
        if (previous) {
            if (module != (HMODULE)-1) FreeLibrary(module);
            module = previous;
        }
    }
    return module == (HMODULE)-1 ? NULL : GetProcAddress(module, name);
}

static HRESULT WINAPI
legacy_CoCreateGuid(GUID *guid)
{
    __typeof__(&CoCreateGuid) function = (__typeof__(&CoCreateGuid))legacy_ole("CoCreateGuid");
    return function ? function(guid) : E_NOTIMPL;
}

static HRESULT WINAPI
legacy_StringFromCLSID(REFCLSID guid, LPOLESTR *result)
{
    __typeof__(&StringFromCLSID) function = (__typeof__(&StringFromCLSID))legacy_ole("StringFromCLSID");
    return function ? function(guid, result) : E_NOTIMPL;
}

static void WINAPI
legacy_CoTaskMemFree(LPVOID memory)
{
    __typeof__(&CoTaskMemFree) function = (__typeof__(&CoTaskMemFree))legacy_ole("CoTaskMemFree");
    if (function) function(memory);
    else SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
}
#define CoCreateGuid legacy_CoCreateGuid
#define StringFromCLSID legacy_StringFromCLSID
#define CoTaskMemFree legacy_CoTaskMemFree
#endif
