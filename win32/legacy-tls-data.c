/* Public domain. Native TLS data declarations adapted from MinGW-w64's
 * crt/tlssup.c, originally written by Kai Tietz.
 * Keep this object separate: only code using native TLS should pull it in.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
extern PIMAGE_TLS_CALLBACK __xl_a;
__attribute__((used)) ULONG _tls_index=0;
__attribute__((section(".tls"),used)) char *_tls_start=NULL;
__attribute__((section(".tls$ZZZ"),used)) char *_tls_end=NULL;
__attribute__((used)) const IMAGE_TLS_DIRECTORY _tls_used={
    (ULONG_PTR)&_tls_start,(ULONG_PTR)&_tls_end,
    (ULONG_PTR)&_tls_index,(ULONG_PTR)(&__xl_a+1),0,0
};
