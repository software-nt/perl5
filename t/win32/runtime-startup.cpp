#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <process.h>
#include <signal.h>
#include <float.h>
#include <exception>

static volatile LONG constructed, destroyed;
static volatile sig_atomic_t caught;
struct object {
    object() { InterlockedIncrement(&constructed); }
    ~object() { InterlockedIncrement(&destroyed); }
};
static object global;
#ifndef NO_NATIVE_TLS
static thread_local object local;
#endif
static void on_exit(void) { printf("atexit constructed=%ld destroyed=%ld\n",constructed,destroyed); }
static void on_fpe(int number) { caught=number; }
static unsigned __stdcall worker(void *) {
#ifdef NO_NATIVE_TLS
    object local;
#else
    (void)&local;
#endif
    try { throw 23; } catch(int n) {return n;}
}
int main(int argc,char **argv,char **env)
{
    setvbuf(stdout,NULL,_IONBF,0);
    DWORD code;unsigned id;HANDLE thread;
    printf("constructors=%ld fpu=%x argc=%d env=%d\n",constructed,_controlfp(0,0),argc,env!=NULL);
    if (constructed!=1) return 2;
    for(int i=1;i<argc;i++) printf("arg=%s\n",argv[i]);
    if(atexit(on_exit)) return 3;
#ifdef NO_NATIVE_TLS
    object local;
#else
    (void)&local;
#endif
    thread=(HANDLE)_beginthreadex(NULL,0,worker,NULL,0,&id);
    if (!thread || WaitForSingleObject(thread,10000)!=WAIT_OBJECT_0 ||
        !GetExitCodeThread(thread,&code) || code!=23) return 4;
    CloseHandle(thread);
    printf("thread constructed=%ld destroyed=%ld\n",constructed,destroyed);
    if(constructed!=3 || destroyed!=1) return 5;
    try { throw 42; } catch(int n) { if(n!=42)return 6;puts("C++ exception caught"); }
    /* The NT3 CRTs terminate on this synthetic SEH fault in both the
     * conventional executable and DLL-startup control. */
    if ((GetVersion() & 0x800000ffUL) == 3) {
        puts("synthetic SEH check skipped on native NT3 CRT");
    } else {
    signal(SIGFPE,on_fpe);
    RaiseException(EXCEPTION_FLT_DIVIDE_BY_ZERO,0,0,NULL);
    printf("SEH signal=%d expected=%d\n",caught,SIGFPE);
    if(caught!=SIGFPE)return 7;
    }
    puts("startup check passed");
    return 0;
}
