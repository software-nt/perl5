/* UTF-8 conversion for NT3 systems without code page 65001. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <limits.h>

static BOOL nt3_without_utf8(void)
{
    DWORD version = GetVersion();
    return !(version & 0x80000000UL) && LOBYTE(LOWORD(version)) == 3
        && !IsValidCodePage(CP_UTF8);
}

static int conversion_error(DWORD error)
{
    SetLastError(error);
    return 0;
}

static unsigned long read_utf16(const WCHAR *source, int length, int *used, BOOL *valid)
{
    unsigned long first = source[0];
    *used = 1; *valid = TRUE;
    if (first >= 0xd800 && first <= 0xdbff && length >= 2 &&
        source[1] >= 0xdc00 && source[1] <= 0xdfff) {
        *used = 2;
        return 0x10000 + ((first - 0xd800) << 10) + source[1] - 0xdc00;
    }
    if (first >= 0xd800 && first <= 0xdfff) {
        *valid = FALSE;
        return 0xfffd;
    }
    return first;
}

int WINAPI PerlNT3WideCharToMultiByte(UINT page, DWORD flags, LPCWSTR source,
    int length, LPSTR output, int capacity, LPCSTR replacement, LPBOOL used_replacement)
{
    int offset, required = 0, pass;
    if (page != CP_UTF8 || !nt3_without_utf8())
        return WideCharToMultiByte(page,flags,source,length,output,capacity,replacement,used_replacement);
    if (!source || length == 0 || length < -1 || capacity < 0 ||
        (capacity && !output) || replacement || used_replacement || (const void *)source == (void *)output)
        return conversion_error(ERROR_INVALID_PARAMETER);
    if (flags & ~WC_ERR_INVALID_CHARS) return conversion_error(ERROR_INVALID_FLAGS);
    if (length == -1) {
        length = 0;
        do { if (length == INT_MAX) return conversion_error(ERROR_INVALID_PARAMETER); }
        while (source[length++]);
    }
    for (pass = 0; pass < 2; pass++) {
        int written = 0;
        for (offset = 0; offset < length;) {
            BOOL valid;
            int used, width, index;
            unsigned long point = read_utf16(source+offset,length-offset,&used,&valid);
            if (!valid && (flags & WC_ERR_INVALID_CHARS)) return conversion_error(ERROR_NO_UNICODE_TRANSLATION);
            offset += used;
            width = point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
            if (written > INT_MAX-width) return conversion_error(ERROR_INSUFFICIENT_BUFFER);
            if (pass) {
                if (width == 1) output[written] = (char)point;
                else {
                    for (index=width-1;index>0;index--) {
                        output[written+index] = (char)(0x80 | (point & 63)); point >>= 6;
                    }
                    output[written] = (char)((width == 2 ? 0xc0 : width == 3 ? 0xe0 : 0xf0) | point);
                }
            }
            written += width;
        }
        if (!pass) {
            required = written;
            if (!capacity) return required;
            if (capacity < required) return conversion_error(ERROR_INSUFFICIENT_BUFFER);
        }
    }
    return required;
}

static unsigned long read_utf8(const unsigned char *source, int length, int *used, BOOL *valid)
{
    unsigned long point = source[0];
    int width, index;
    *used = 1; *valid = TRUE;
    if (point < 0x80) return point;
    if (point >= 0xc2 && point <= 0xdf) { width=2; point &= 31; }
    else if (point >= 0xe0 && point <= 0xef) { width=3; point &= 15; }
    else if (point >= 0xf0 && point <= 0xf4) { width=4; point &= 7; }
    else goto invalid;
    for (index=1;index<width;index++) {
        if (index >= length || (source[index] & 0xc0) != 0x80) goto invalid;
        if (index == 1 && ((source[0] == 0xe0 && source[1] < 0xa0) ||
                          (source[0] == 0xed && source[1] >= 0xa0) ||
                          (source[0] == 0xf0 && source[1] < 0x90) ||
                          (source[0] == 0xf4 && source[1] >= 0x90))) goto invalid;
        point = (point << 6) | (source[index] & 63);
        (*used)++;
    }
    return point;
invalid:
    *valid = FALSE;
    return 0xfffd;
}

int WINAPI PerlNT3MultiByteToWideChar(UINT page, DWORD flags, LPCSTR source,
    int length, LPWSTR output, int capacity)
{
    int offset, required = 0, pass;
    if (page != CP_UTF8 || !nt3_without_utf8())
        return MultiByteToWideChar(page,flags,source,length,output,capacity);
    if (!source || length == 0 || length < -1 || capacity < 0 ||
        (capacity && !output) || (const void *)source == (void *)output)
        return conversion_error(ERROR_INVALID_PARAMETER);
    if (flags & ~MB_ERR_INVALID_CHARS) return conversion_error(ERROR_INVALID_FLAGS);
    if (length == -1) {
        length = 0;
        do { if (length == INT_MAX) return conversion_error(ERROR_INVALID_PARAMETER); }
        while (source[length++]);
    }
    for (pass=0;pass<2;pass++) {
        int written = 0;
        for (offset=0;offset<length;) {
            BOOL valid;
            int used, width;
            unsigned long point = read_utf8((const unsigned char *)source+offset,length-offset,&used,&valid);
            if (!valid && (flags & MB_ERR_INVALID_CHARS)) return conversion_error(ERROR_NO_UNICODE_TRANSLATION);
            offset += used;
            width = point > 0xffff ? 2 : 1;
            if (written > INT_MAX-width) return conversion_error(ERROR_INSUFFICIENT_BUFFER);
            if (pass) {
                if (width == 1) output[written] = (WCHAR)point;
                else {
                    point -= 0x10000;
                    output[written] = (WCHAR)(0xd800 | (point >> 10));
                    output[written+1] = (WCHAR)(0xdc00 | (point & 1023));
                }
            }
            written += width;
        }
        if (!pass) {
            required = written;
            if (!capacity) return required;
            if (capacity < required) return conversion_error(ERROR_INSUFFICIENT_BUFFER);
        }
    }
    return required;
}
