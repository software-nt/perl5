/* Legacy Windows adapters. Native APIs remain the first choice. */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <stddef.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include <errno.h>

/* Preserve the native XP+ generator; older Windows uses its secure CSP. */
BOOLEAN NTAPI
PerlLegacyRandom(PVOID buffer, ULONG size)
{
    typedef BOOLEAN (WINAPI *random_fn)(PVOID, ULONG);
    typedef BOOL (WINAPI *acquire_fn)(HCRYPTPROV *, LPCSTR, LPCSTR, DWORD, DWORD);
    typedef BOOL (WINAPI *generate_fn)(HCRYPTPROV, DWORD, BYTE *);
    typedef BOOL (WINAPI *release_fn)(HCRYPTPROV, DWORD);
    HMODULE module = GetModuleHandleA("advapi32.dll");
    random_fn native = module ? (random_fn)GetProcAddress(module, "SystemFunction036") : NULL;
    acquire_fn acquire = module ? (acquire_fn)GetProcAddress(module, "CryptAcquireContextA") : NULL;
    generate_fn generate = module ? (generate_fn)GetProcAddress(module, "CryptGenRandom") : NULL;
    release_fn release = module ? (release_fn)GetProcAddress(module, "CryptReleaseContext") : NULL;
    HCRYPTPROV provider;
    BOOL result;
    DWORD error;
    if (native)
        return native(buffer, size);
    if (!acquire || !generate || !release) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    if (!acquire(&provider, NULL, NULL, PROV_RSA_FULL,
                 CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) {
        /* NT 4's CSP lacks CRYPT_SILENT. VERIFYCONTEXT needs no private keys. */
        if (GetLastError() != NTE_BAD_FLAGS ||
            !acquire(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT))
            return FALSE;
    }
    result = generate(provider, size, (BYTE *)buffer);
    error = GetLastError();
    release(provider, 0);
    SetLastError(error);
    return result ? TRUE : FALSE;
}

/* The MSVCRT shipped for 9x rejects socket handles in _open_osfhandle.
 * Reserve a CRT descriptor normally, then replace its NUL handle, as Perl's
 * original Win9x backend did. Never use this private layout on an NT system. */
struct legacy_ioinfo {
    intptr_t handle;
    char flags, pipe_character;
    int lock_initialized;
    CRITICAL_SECTION lock;
};

int PerlLegacyOpenOsfhandle(intptr_t handle, int flags)
{
    int fd = _open_osfhandle(handle, flags);
    int socket_type, length = sizeof(socket_type);
    struct legacy_ioinfo **blocks, *entry;
    HANDLE nul;
    if (fd != -1 || !(GetVersion() & 0x80000000UL))
        return fd;
    if (getsockopt((SOCKET)handle, SOL_SOCKET, SO_TYPE,
                   (char *)&socket_type, &length) == SOCKET_ERROR)
        return -1;
    blocks = (struct legacy_ioinfo **)GetProcAddress(GetModuleHandleA("msvcrt.dll"), "__pioinfo");
    if (!blocks) {
        errno = ENOSYS;
        return -1;
    }
    fd = _open("NUL", _O_RDWR | _O_BINARY | (flags & _O_NOINHERIT));
    if (fd < 0)
        return -1;
    nul = (HANDLE)_get_osfhandle(fd);
    entry = &blocks[fd >> 5][fd & 31];
    if (entry->handle != (intptr_t)nul || !entry->lock_initialized) {
        _close(fd);
        errno = ENOSYS;
        return -1;
    }
    EnterCriticalSection(&entry->lock);
    CloseHandle(nul);
    entry->handle = handle;
    entry->flags = 0x01 | 0x40; /* FOPEN | FDEV */
    if (flags & _O_NOINHERIT) entry->flags |= 0x10;
    if (flags & _O_APPEND) entry->flags |= 0x20;
    if (flags & _O_TEXT) entry->flags |= 0x80;
    LeaveCriticalSection(&entry->lock);
    return fd;
}

int WINAPI
PerlLegacyWideCharToMultiByte(UINT page, DWORD flags, LPCWSTR wide, int wide_count,
                            LPSTR narrow, int narrow_count, LPCSTR replacement,
                            LPBOOL used_replacement)
{
#ifdef PERL_WINDOWS_NT3
    extern int WINAPI PerlNT3WideCharToMultiByte(UINT, DWORD, LPCWSTR, int, LPSTR, int, LPCSTR, LPBOOL);
    if (page == CP_UTF8)
        return PerlNT3WideCharToMultiByte(page, flags, wide, wide_count, narrow, narrow_count, replacement, used_replacement);
#endif
    int result = WideCharToMultiByte(page, flags, wide, wide_count, narrow,
                                   narrow_count, replacement, used_replacement);
    /* NT 4 and Windows 95 reject the flag added in Windows 98/2000. */
    if (!result && (GetLastError() == ERROR_INVALID_FLAGS
#ifdef PERL_WINDOWS_NT31
                   || (GetLastError() == ERROR_INVALID_PARAMETER &&
                       LOBYTE(LOWORD(GetVersion())) == 3 &&
                       HIBYTE(LOWORD(GetVersion())) == 10)
#endif
                  ) &&
        (flags & WC_NO_BEST_FIT_CHARS) &&
        ((GetVersion() & 0x80000000UL) || LOBYTE(LOWORD(GetVersion())) < 5))
        result = WideCharToMultiByte(page, flags & ~WC_NO_BEST_FIT_CHARS, wide,
                                    wide_count, narrow, narrow_count,
                                    replacement, used_replacement);
    return result;
}

static DWORD legacy_native_id(DWORD id)
{
    return (GetVersion() & 0x80000000UL) && (LONG)id > 0 ? 0UL - id : id;
}

HANDLE WINAPI PerlLegacyOpenProcess(DWORD access, BOOL inherit, DWORD id)
{
    return OpenProcess(access, inherit, legacy_native_id(id));
}

BOOL WINAPI PerlLegacyPostThreadMessageA(DWORD id, UINT message, WPARAM wparam, LPARAM lparam)
{
    return PostThreadMessageA(legacy_native_id(id), message, wparam, lparam);
}

BOOL WINAPI
PerlLegacyGetModuleHandleExA(DWORD flags, LPCSTR address, HMODULE *module)
{
    typedef BOOL (WINAPI *function_type)(DWORD, LPCSTR, HMODULE *);
    function_type function = (function_type)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetModuleHandleExA");
    MEMORY_BASIC_INFORMATION info;
    if (function)
        return function(flags, address, module);
    if (!module || flags != (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (!VirtualQuery(address, &info, sizeof(info)) || info.Type != MEM_IMAGE) {
        SetLastError(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    *module = (HMODULE)info.AllocationBase;
    return TRUE;
}

BOOL WINAPI
PerlLegacyCreateHardLinkW(LPCWSTR link, LPCWSTR target, LPSECURITY_ATTRIBUTES attributes)
{
    typedef BOOL (WINAPI *function_type)(LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES);
    typedef BOOLEAN (NTAPI *path_type)(PCWSTR, PUNICODE_STRING, PWSTR *, PVOID);
    typedef VOID (NTAPI *free_type)(PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *set_type)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
    typedef ULONG (NTAPI *error_type)(NTSTATUS);
    struct link_information {
        BOOLEAN replace;
        HANDLE directory;
        ULONG length;
        WCHAR name[1];
    } *info;
    function_type function = (function_type)GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateHardLinkW");
    HMODULE ntdll;
    path_type path;
    free_type release;
    set_type set;
    error_type translate;
    UNICODE_STRING name;
    IO_STATUS_BLOCK io;
    NTSTATUS status;
    DWORD size, error;
    HANDLE file;
    if (function)
        return function(link, target, attributes);
    if ((GetVersion() & 0x80000000UL) || attributes) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    ntdll = GetModuleHandleA("ntdll.dll");
    path = (path_type)GetProcAddress(ntdll, "RtlDosPathNameToNtPathName_U");
    release = (free_type)GetProcAddress(ntdll, "RtlFreeUnicodeString");
    set = (set_type)GetProcAddress(ntdll, "NtSetInformationFile");
    translate = (error_type)GetProcAddress(ntdll, "RtlNtStatusToDosError");
    if (!path || !release || !set || !translate) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    file = CreateFileW(target, FILE_WRITE_ATTRIBUTES,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    if (!path(link, &name, NULL, NULL)) {
        CloseHandle(file);
        SetLastError(ERROR_PATH_NOT_FOUND);
        return FALSE;
    }
    size = offsetof(struct link_information, name) + name.Length;
    info = (struct link_information *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
    if (!info) {
        release(&name);
        CloseHandle(file);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    /* BackupWrite's BACKUP_LINK replaces existing names. FileLinkInformation
     * with ReplaceIfExists = FALSE makes the filesystem reject them atomically. */
    info->length = name.Length;
    memcpy(info->name, name.Buffer, name.Length);
    status = set(file, &io, info, size, 11 /* FileLinkInformation */);
    error = status < 0 ? translate(status) : ERROR_SUCCESS;
    HeapFree(GetProcessHeap(), 0, info);
    release(&name);
    CloseHandle(file);
    SetLastError(error);
    return status >= 0;
}

BOOL WINAPI
PerlLegacyMoveFileExA(LPCSTR old, LPCSTR destination, DWORD flags)
{
    char full[MAX_PATH], backup[MAX_PATH], old_short[MAX_PATH], new_short[MAX_PATH];
    char *leaf;
    DWORD length, attributes, source_attributes, error;
    BOOL same, result;
    if (!(GetVersion() & 0x80000000UL))
        return MoveFileExA(old, destination, flags);
    if (flags & ~(MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    if (MoveFileA(old, destination)) return TRUE;
    error = GetLastError();
    source_attributes = GetFileAttributesA(old);
    if (source_attributes == INVALID_FILE_ATTRIBUTES) {
        SetLastError(error);
        return FALSE;
    }
    attributes = GetFileAttributesA(destination);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        SetLastError(error);
        return FALSE;
    }
    length = GetFullPathNameA(old, MAX_PATH, full, NULL);
    same = length && length < MAX_PATH && GetShortPathNameA(full, old_short, MAX_PATH);
    length = GetFullPathNameA(destination, MAX_PATH, full, NULL);
    same = same && length && length < MAX_PATH && GetShortPathNameA(full, new_short, MAX_PATH) &&
           !_stricmp(old_short, new_short);
    if (!same && (!(flags & MOVEFILE_REPLACE_EXISTING) ||
                  (attributes & FILE_ATTRIBUTE_DIRECTORY))) {
        SetLastError(error);
        return FALSE;
    }
    length = GetFullPathNameA(destination, MAX_PATH, full, &leaf);
    if (!length) return FALSE;
    if (length >= MAX_PATH || !leaf) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    *leaf = '\0';
    if (!GetTempFileNameA(full, "plr", 0, backup)) return FALSE;
    if (!DeleteFileA(backup)) return FALSE;
    if (!MoveFileA(destination, backup)) return FALSE;
    /* Keep the previous destination recoverable until the source move succeeds.
     * A same-file alias/case rename moves the saved source to its new spelling. */
    result = MoveFileA(same ? backup : old, destination);
    error = result ? ERROR_SUCCESS : GetLastError();
    if (!result)
        MoveFileA(backup, destination);
    else if (!same)
        DeleteFileA(backup);
    SetLastError(error);
    return result;
}

/* NT 4's process information prefix; thread records follow each prefix.
 * A mapping provides a real handle with normal CloseHandle semantics. */
struct legacy_process_prefix {
    ULONG next, threads, reserved[6];
    LARGE_INTEGER created, user, kernel;
    UNICODE_STRING name;
    LONG priority;
    HANDLE pid, parent;
};

struct legacy_snapshot {
    DWORD magic, count, index, size;
    PROCESSENTRY32 entries[1];
};

HANDLE WINAPI
PerlLegacySnapshot(DWORD flags, DWORD pid)
{
    typedef HANDLE (WINAPI *native_type)(DWORD, DWORD);
    typedef NTSTATUS (NTAPI *query_type)(ULONG, PVOID, ULONG, PULONG);
    native_type native = (native_type)GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateToolhelp32Snapshot");
    query_type query;
    BYTE *buffer = NULL;
    ULONG capacity = 65536, needed = 0, offset, count = 0, i, bytes;
    DWORD error = ERROR_SUCCESS;
    NTSTATUS status;
    HANDLE mapping = INVALID_HANDLE_VALUE;
    struct legacy_snapshot *snapshot;
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes), NULL, TRUE };
    if (native)
        return native(flags, pid);
    if ((flags & ~TH32CS_INHERIT) != TH32CS_SNAPPROCESS) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return INVALID_HANDLE_VALUE;
    }
    query = (query_type)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation");
    if (!query) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return INVALID_HANDLE_VALUE;
    }
    for (;;) {
        buffer = (BYTE *)HeapAlloc(GetProcessHeap(), 0, capacity);
        if (!buffer) {
            error = ERROR_NOT_ENOUGH_MEMORY;
            goto done;
        }
        status = query(5 /* SystemProcessInformation */, buffer, capacity, &needed);
        if (status != (NTSTATUS)0xc0000004L)
            break;
        HeapFree(GetProcessHeap(), 0, buffer);
        buffer = NULL;
        if (capacity >= 128 * 1024 * 1024) {
            error = ERROR_NOT_ENOUGH_MEMORY;
            goto done;
        }
        capacity = needed > capacity && needed < 128 * 1024 * 1024 ? needed : capacity * 2;
    }
    if (status < 0) {
        error = ERROR_GEN_FAILURE;
        goto done;
    }
    for (offset = 0;;) {
        struct legacy_process_prefix *entry;
        if (offset > capacity - sizeof(*entry)) {
            error = ERROR_INVALID_DATA;
            goto done;
        }
        entry = (struct legacy_process_prefix *)(buffer + offset);
        count++;
        if (!entry->next)
            break;
        if (entry->next < sizeof(*entry) || entry->next > capacity - offset) {
            error = ERROR_INVALID_DATA;
            goto done;
        }
        offset += entry->next;
    }
    if (count > (MAXDWORD - offsetof(struct legacy_snapshot, entries)) / sizeof(PROCESSENTRY32)) {
        error = ERROR_NOT_ENOUGH_MEMORY;
        goto done;
    }
    bytes = offsetof(struct legacy_snapshot, entries) + count * sizeof(PROCESSENTRY32);
    mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, flags & TH32CS_INHERIT ? &attributes : NULL,
                                 PAGE_READWRITE, 0, bytes, NULL);
    if (!mapping) {
        error = GetLastError();
        mapping = INVALID_HANDLE_VALUE;
        goto done;
    }
    snapshot = (struct legacy_snapshot *)MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, bytes);
    if (!snapshot) {
        error = GetLastError();
        CloseHandle(mapping);
        mapping = INVALID_HANDLE_VALUE;
        goto done;
    }
    snapshot->magic = 0x50534e50;
    snapshot->count = count;
    snapshot->index = 0;
    snapshot->size = bytes;
    for (i = offset = 0; i < count; i++) {
        struct legacy_process_prefix *item = (struct legacy_process_prefix *)(buffer + offset);
        PROCESSENTRY32 *entry = &snapshot->entries[i];
        memset(entry, 0, sizeof(*entry));
        entry->dwSize = sizeof(*entry);
        entry->th32ProcessID = (DWORD)(ULONG_PTR)item->pid;
        entry->th32ParentProcessID = (DWORD)(ULONG_PTR)item->parent;
        entry->cntThreads = item->threads;
        entry->pcPriClassBase = item->priority;
        if (item->name.Buffer && item->name.Length &&
            (BYTE *)item->name.Buffer >= buffer &&
            (BYTE *)item->name.Buffer <= buffer + capacity - item->name.Length) {
            WideCharToMultiByte(CP_ACP, 0, item->name.Buffer, item->name.Length / sizeof(WCHAR),
                                entry->szExeFile, MAX_PATH - 1, NULL, NULL);
        }
        offset += item->next;
    }
    UnmapViewOfFile(snapshot);
done:
    if (buffer)
        HeapFree(GetProcessHeap(), 0, buffer);
    SetLastError(error);
    return mapping;
}

static BOOL
legacy_read_snapshot(HANDLE handle, LPPROCESSENTRY32 entry, BOOL first)
{
    struct legacy_snapshot *snapshot;
    DWORD error;
    if (!entry || entry->dwSize != sizeof(*entry)) {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }
    snapshot = (struct legacy_snapshot *)MapViewOfFile(handle, FILE_MAP_WRITE, 0, 0, 0);
    if (!snapshot)
        return FALSE;
    if (snapshot->magic != 0x50534e50 || snapshot->size < offsetof(struct legacy_snapshot, entries) ||
        snapshot->count > (snapshot->size - offsetof(struct legacy_snapshot, entries)) / sizeof(*entry)) {
        error = ERROR_INVALID_HANDLE;
    } else {
        if (first)
            snapshot->index = 0;
        if (snapshot->index >= snapshot->count)
            error = ERROR_NO_MORE_FILES;
        else {
            *entry = snapshot->entries[snapshot->index++];
            error = ERROR_SUCCESS;
        }
    }
    UnmapViewOfFile(snapshot);
    SetLastError(error);
    return error == ERROR_SUCCESS;
}

BOOL WINAPI
PerlLegacyProcessFirst(HANDLE handle, LPPROCESSENTRY32 entry)
{
    typedef BOOL (WINAPI *function_type)(HANDLE, LPPROCESSENTRY32);
    function_type native = (function_type)GetProcAddress(GetModuleHandleA("kernel32.dll"), "Process32First");
    return native ? native(handle, entry) : legacy_read_snapshot(handle, entry, TRUE);
}

BOOL WINAPI
PerlLegacyProcessNext(HANDLE handle, LPPROCESSENTRY32 entry)
{
    typedef BOOL (WINAPI *function_type)(HANDLE, LPPROCESSENTRY32);
    function_type native = (function_type)GetProcAddress(GetModuleHandleA("kernel32.dll"), "Process32Next");
    return native ? native(handle, entry) : legacy_read_snapshot(handle, entry, FALSE);
}
