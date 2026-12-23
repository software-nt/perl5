/* CRTDLL supplements for the bounded NT3.1 interpreter experiment. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <locale.h>
#include <errno.h>
#include <io.h>
#include <limits.h>

/* Windows 11 forwards CRTDLL to MSVCRT. Use native wide CRT APIs only when
 * allocation, FILE objects and descriptors belong to that same CRT instance. */
static FARPROC native_crt(const char *name)
{
	static PVOID volatile cached;
	HMODULE legacy = GetModuleHandleA("crtdll.dll");
	HMODULE modern = (HMODULE)InterlockedCompareExchangePointer(&cached, NULL, NULL);
	if (!modern) {
		WCHAR path[MAX_PATH];
		UINT length = GetSystemDirectoryW(path, MAX_PATH);
		if (length && length + 12 <= MAX_PATH) {
			wcscpy(path + length, L"\\msvcrt.dll");
			modern = LoadLibraryW(path);
		}
		if (!modern || !legacy ||
		    GetProcAddress(legacy, "malloc") != GetProcAddress(modern, "malloc") ||
		    GetProcAddress(legacy, "_iob") != GetProcAddress(modern, "_iob") ||
		    GetProcAddress(legacy, "_open") != GetProcAddress(modern, "_open")) {
			if (modern)
				FreeLibrary(modern);
			modern = (HMODULE)-1;
		}
		{
			HMODULE other = InterlockedCompareExchangePointer(&cached, modern, NULL);
			if (other) {
				if (modern != (HMODULE)-1)
					FreeLibrary(modern);
				modern = other;
			}
		}
	}
	return modern == (HMODULE)-1 ? NULL : GetProcAddress(modern, name);
}


/* MinGW's CRTDLL library supplies dummy stdio locks. Use the matching CRT's
 * real locks on modern Windows, and serialize our legacy formatter calls. */
static CRITICAL_SECTION formatter_lock;
static LONG formatter_ready;

static void formatter_enter(void)
{
    if (InterlockedCompareExchange(&formatter_ready,1,0)==0) {
        InitializeCriticalSection(&formatter_lock);
        InterlockedExchange(&formatter_ready,2);
    }
    while (InterlockedCompareExchange(&formatter_ready,2,2)!=2) Sleep(0);
    EnterCriticalSection(&formatter_lock);
}

void __cdecl PerlNT31Lock(int number)
{
    typedef void (__cdecl *fn)(int);
    fn native=(fn)native_crt("_lock");
    if (native) native(number); else formatter_enter();
}

void __cdecl PerlNT31Unlock(int number)
{
    typedef void (__cdecl *fn)(int);
    fn native=(fn)native_crt("_unlock");
    if (native) native(number); else LeaveCriticalSection(&formatter_lock);
}

static WCHAR locale_result[512];

WCHAR *__cdecl PerlNT31WSetLocale(int category,const WCHAR *locale)
{
    typedef WCHAR *(__cdecl *fn)(int,const WCHAR *);
    fn native=(fn)native_crt("_wsetlocale");
    char name[512];
    const char *result;
    if (native) return native(category,locale);
    if (locale && !WideCharToMultiByte(CP_ACP,0,locale,-1,name,sizeof(name),NULL,NULL)) {
        errno=EINVAL;return NULL;
    }
    result=setlocale(category,locale ? name : NULL);
    if (!result) return NULL;
    if (!MultiByteToWideChar(CP_ACP,0,result,-1,locale_result,sizeof(locale_result)/sizeof(WCHAR))) {
        errno=EINVAL;return NULL;
    }
    return locale_result;
}

#define ALIAS(name,implementation) \
    __asm__(".globl _" #name "\n.set _" #name ",_" #implementation); \
    __typeof__(implementation) *import_##name __asm__("__imp__" #name)=implementation
ALIAS(_wsetlocale,PerlNT31WSetLocale);
ALIAS(_lock,PerlNT31Lock);
ALIAS(_unlock,PerlNT31Unlock);

/* MinGW's CRTDLL import library expects 32-bit fgetpos/fsetpos exports.
 * Modern CRTDLL forwards them to MSVCRT's 64-bit implementations, which would
 * overwrite/read beyond MinGW's temporary long. Use the full native ABI when
 * the CRT matches. The legacy emulation below follows MinGW's public-domain
 * stdio/fgetpos.c and stdio/fsetpos.c at the revision in mingw-runtime.
 */
int __cdecl PerlNT31fgetpos(FILE *stream, fpos_t *position)
{
	typedef int (__cdecl *native_fn)(FILE *, fpos_t *);
	typedef int (__cdecl *legacy_fn)(FILE *, long *);
	native_fn native = (native_fn)native_crt("fgetpos");
	legacy_fn legacy;
	__int64 raw;
	long old_position;
	int result, descriptor, previous = errno;
	if (native)
		return native(stream, position);
	legacy = (legacy_fn)GetProcAddress(GetModuleHandleA("crtdll.dll"), "fgetpos");
	errno = 0;
	result = legacy(stream, &old_position);
	if (result || old_position < 0) {
		if (!errno || errno == EINVAL)
			errno = EOVERFLOW;
		*position = old_position;
		return result;
	}
	descriptor = _fileno(stream);
	if (descriptor >= 0) {
		raw = _lseeki64(descriptor, 0, SEEK_CUR);
		if (raw > LONG_MAX && raw - old_position > LONG_MAX / 2) {
			errno = EOVERFLOW;
			*position = -1;
			return -1;
		}
	}
	errno = previous;
	*position = old_position;
	return 0;
}

int __cdecl PerlNT31fsetpos(FILE *stream, const fpos_t *position)
{
	typedef int (__cdecl *native_fn)(FILE *, const fpos_t *);
	typedef int (__cdecl *legacy_fn)(FILE *, const long *);
	native_fn native = (native_fn)native_crt("fsetpos");
	legacy_fn legacy;
	long old_position;
	if (native)
		return native(stream, position);
	legacy = (legacy_fn)GetProcAddress(GetModuleHandleA("crtdll.dll"), "fsetpos");
	if (*position < LONG_MIN) {
		errno = EINVAL;
		return -1;
	}
	if (*position > LONG_MAX) {
		/* Flush and reset stdio buffers before seeking the underlying handle. */
		old_position = LONG_MAX;
		if (fflush(stream) || legacy(stream, &old_position))
			return -1;
		return _lseeki64(_fileno(stream), *position, SEEK_SET) == -1 ? -1 : 0;
	}
	old_position = *position;
	return legacy(stream, &old_position);
}

ALIAS(fgetpos, PerlNT31fgetpos);
ALIAS(fgetpos64, PerlNT31fgetpos);
ALIAS(fsetpos, PerlNT31fsetpos);
ALIAS(fsetpos64, PerlNT31fsetpos);
