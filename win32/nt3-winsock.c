/* Isolated loader experiment: system Winsock 2, or Winsock 1.1 on NT3. */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

static PVOID volatile provider;
static LONG version;

static HMODULE system_dll(const char *name)
{
    char path[MAX_PATH];
    UINT length = GetSystemDirectoryA(path, MAX_PATH), i = 0;
    if (!length || length + 16 >= MAX_PATH) return NULL;
    path[length++] = '\\';
    while ((path[length + i] = name[i]) != 0) i++;
    return LoadLibraryA(path);
}

static FARPROC resolve(const char *name)
{
    HMODULE module = (HMODULE)InterlockedCompareExchangePointer(&provider, NULL, NULL);
    if (!module) {
        HMODULE previous;
        LONG selected = 2;
        module = system_dll("ws2_32.dll");
        if (!module) { selected = 1; module = system_dll("wsock32.dll"); }
        if (!module) module = (HMODULE)-1;
        InterlockedExchange(&version, selected);
        previous = (HMODULE)InterlockedCompareExchangePointer(&provider, module, NULL);
        if (previous) {
            if (module != (HMODULE)-1) FreeLibrary(module);
            module = previous;
        }
    }
    return module == (HMODULE)-1 ? NULL : GetProcAddress(module, name);
}

static void socket_error(int error)
{
    typedef void (WSAAPI *fn)(int);
    fn native = (fn)resolve("WSASetLastError");
    if (native) native(error); else SetLastError(error);
}

/* Winsock 1 sockets cannot be read/written as ordinary CRT handles on NT3.
 * Track only handles created by this provider; never probe unrelated pipes. */
struct socket_entry {
    SOCKET value;
    struct socket_entry *next;
#ifdef PERL_WINDOWS_NT31
    ULONG references;
#endif
};
static struct socket_entry *sockets;
static CRITICAL_SECTION sockets_lock;
static LONG sockets_ready;

static void lock_sockets(void)
{
    if (InterlockedCompareExchange(&sockets_ready,1,0) == 0) {
        InitializeCriticalSection(&sockets_lock);
        InterlockedExchange(&sockets_ready,2);
    }
    while (InterlockedCompareExchange(&sockets_ready,2,2) != 2) Sleep(0);
    EnterCriticalSection(&sockets_lock);
}

BOOL WINAPI PerlNT3IsSocket(SOCKET value)
{
    struct socket_entry *entry;
    BOOL result = FALSE;
    if (version != 1) return FALSE;
    lock_sockets();
    for (entry=sockets;entry;entry=entry->next) {
        if (entry->value == value) {result=TRUE;break;}
    }
    LeaveCriticalSection(&sockets_lock);
    return result;
}

#ifdef PERL_WINDOWS_NT31
BOOL WINAPI PerlNT31RetainSocket(SOCKET value)
{
    struct socket_entry *entry;
    BOOL result=FALSE;
    lock_sockets();
    for (entry=sockets;entry;entry=entry->next) {
        if (entry->value == value && entry->references != MAXDWORD) {
            entry->references++;result=TRUE;break;
        }
    }
    LeaveCriticalSection(&sockets_lock);
    return result;
}
#endif

static SOCKET remember_socket(SOCKET value)
{
    struct socket_entry *entry;
    if (value == INVALID_SOCKET || version != 1) return value;
    entry = HeapAlloc(GetProcessHeap(),0,sizeof(*entry));
    if (!entry) {
        typedef int (WSAAPI *close_fn)(SOCKET);
        close_fn close_socket = (close_fn)resolve("closesocket");
        if (close_socket) close_socket(value);
        socket_error(WSAENOBUFS);
        return INVALID_SOCKET;
    }
    entry->value=value;
#ifdef PERL_WINDOWS_NT31
    entry->references=1;
#endif
    lock_sockets();entry->next=sockets;sockets=entry;
    LeaveCriticalSection(&sockets_lock);
    return value;
}

SOCKET WSAAPI PerlNT3_socket(int af, int type, int protocol)
{
    typedef SOCKET (WSAAPI *fn)(int,int,int);
    fn native = (fn)resolve("socket");
    if (!native) {socket_error(WSASYSNOTREADY);return INVALID_SOCKET;}
    return remember_socket(native(af,type,protocol));
}

SOCKET WSAAPI PerlNT3_accept(SOCKET socket, struct sockaddr *address, int *length)
{
    typedef SOCKET (WSAAPI *fn)(SOCKET,struct sockaddr *,int *);
    fn native = (fn)resolve("accept");
    if (!native) {socket_error(WSASYSNOTREADY);return INVALID_SOCKET;}
    return remember_socket(native(socket,address,length));
}

int WSAAPI PerlNT3_closesocket(SOCKET value)
{
    typedef int (WSAAPI *fn)(SOCKET);
    typedef int (WSAAPI *error_fn)(void);
    fn native = (fn)resolve("closesocket");
    struct socket_entry **link, *found=NULL;
    int result, error=0;
    if (!native) {socket_error(WSASYSNOTREADY);return SOCKET_ERROR;}
    if (version == 1) {
        lock_sockets();
        for (link=&sockets;*link;link=&(*link)->next) {
            if ((*link)->value == value) {
#ifdef PERL_WINDOWS_NT31
                if ((*link)->references>1) {
                    (*link)->references--;
                    LeaveCriticalSection(&sockets_lock);
                    return 0;
                }
#endif
                found=*link;*link=found->next;break;
            }
        }
        LeaveCriticalSection(&sockets_lock);
    }
    result=native(value);
    if (result == SOCKET_ERROR) {
        error_fn get_error = (error_fn)resolve("WSAGetLastError");
        error=get_error ? get_error() : GetLastError();
    }
    if (found) {
        if (result == SOCKET_ERROR && error != WSAENOTSOCK) {
            lock_sockets();found->next=sockets;sockets=found;
            LeaveCriticalSection(&sockets_lock);
        }
        else HeapFree(GetProcessHeap(),0,found);
    }
    if (result == SOCKET_ERROR) socket_error(error);
    return result;
}

#define FORWARD(result, name, parameters, arguments, failure) \
result WSAAPI PerlNT3_##name parameters { \
    typedef result (WSAAPI *fn) parameters; \
    fn native = (fn)resolve(#name); \
    if (!native) { socket_error(WSAEOPNOTSUPP); return failure; } \
    return native arguments; \
}

FORWARD(int, WSACleanup, (void), (), SOCKET_ERROR)
FORWARD(int, __WSAFDIsSet, (SOCKET s, fd_set *set), (s, set), 0)
FORWARD(int, bind, (SOCKET s, const struct sockaddr *a, int n), (s,a,n), SOCKET_ERROR)
FORWARD(int, connect, (SOCKET s, const struct sockaddr *a, int n), (s,a,n), SOCKET_ERROR)
FORWARD(struct hostent *, gethostbyaddr, (const char *a, int n, int type), (a,n,type), NULL)
FORWARD(struct hostent *, gethostbyname, (const char *a), (a), NULL)
FORWARD(int, gethostname, (char *a, int n), (a,n), SOCKET_ERROR)
FORWARD(int, getpeername, (SOCKET s, struct sockaddr *a, int *n), (s,a,n), SOCKET_ERROR)
FORWARD(struct protoent *, getprotobyname, (const char *a), (a), NULL)
FORWARD(struct protoent *, getprotobynumber, (int number), (number), NULL)
FORWARD(struct servent *, getservbyname, (const char *a, const char *p), (a,p), NULL)
FORWARD(struct servent *, getservbyport, (int port, const char *p), (port,p), NULL)
FORWARD(int, getsockname, (SOCKET s, struct sockaddr *a, int *n), (s,a,n), SOCKET_ERROR)
/* Winsock 1 can signal a failed nonblocking connect while SO_ERROR stays
 * zero. Report its native not-connected error instead of apparent success. */
int WSAAPI PerlNT3_getsockopt(SOCKET s, int level, int option, char *value, int *length)
{
    typedef int (WSAAPI *opt_fn)(SOCKET,int,int,char *,int *);
    typedef int (WSAAPI *select_fn)(int,fd_set *,fd_set *,fd_set *,const struct timeval *);
    typedef int (WSAAPI *peer_fn)(SOCKET,struct sockaddr *,int *);
    typedef int (WSAAPI *error_fn)(void);
    opt_fn native = (opt_fn)resolve("getsockopt");
    select_fn ready;
    peer_fn peer;
    error_fn last_error;
    int result;
    if (!native) {socket_error(WSAEOPNOTSUPP);return SOCKET_ERROR;}
    if (version != 1 || level != SOL_SOCKET || option != SO_ERROR)
        return native(s,level,option,value,length);
    ready = (select_fn)resolve("select");
    peer = (peer_fn)resolve("getpeername");
    last_error = (error_fn)resolve("WSAGetLastError");
    result = native(s,level,option,value,length);
    if (!result && value && length && *length >= (int)sizeof(int) && !*(int *)value &&
        ready && peer && last_error) {
        int saved_socket_error = last_error();
        DWORD saved_error = GetLastError();
        int type, size = sizeof(type);
        if (!native(s,SOL_SOCKET,SO_TYPE,(char *)&type,&size) && type == SOCK_STREAM) {
            fd_set exceptions;
            struct timeval timeout;
            struct sockaddr_storage address;
            exceptions.fd_count = 1;
            exceptions.fd_array[0] = s;
            timeout.tv_sec = timeout.tv_usec = 0;
            size = sizeof(address);
            if (ready(0,NULL,NULL,&exceptions,&timeout) > 0 && exceptions.fd_count) {
                /* NT 3.51 can report readiness before the peer state changes. */
                Sleep(1);
                if (peer(s,(struct sockaddr *)&address,&size) == SOCKET_ERROR &&
                    last_error() == WSAENOTCONN)
                    *(int *)value = WSAENOTCONN;
            }
        }
        socket_error(saved_socket_error);
        SetLastError(saved_error);
    }
    return result;
}

FORWARD(u_long, htonl, (u_long n), (n), 0)
FORWARD(u_short, htons, (u_short n), (n), 0)
FORWARD(u_long, ntohl, (u_long n), (n), 0)
FORWARD(u_short, ntohs, (u_short n), (n), 0)
FORWARD(unsigned long, inet_addr, (const char *a), (a), INADDR_NONE)
FORWARD(char *, inet_ntoa, (struct in_addr a), (a), NULL)
FORWARD(int, ioctlsocket, (SOCKET s, long c, u_long *a), (s,c,a), SOCKET_ERROR)
FORWARD(int, listen, (SOCKET s, int n), (s,n), SOCKET_ERROR)
FORWARD(int, recv, (SOCKET s, char *a, int n, int flags), (s,a,n,flags), SOCKET_ERROR)
FORWARD(int, recvfrom, (SOCKET s, char *a, int n, int flags, struct sockaddr *b, int *length), (s,a,n,flags,b,length), SOCKET_ERROR)
FORWARD(int, select, (int n, fd_set *r, fd_set *w, fd_set *e, const struct timeval *t), (n,r,w,e,t), SOCKET_ERROR)
FORWARD(int, send, (SOCKET s, const char *a, int n, int flags), (s,a,n,flags), SOCKET_ERROR)
FORWARD(int, sendto, (SOCKET s, const char *a, int n, int flags, const struct sockaddr *b, int length), (s,a,n,flags,b,length), SOCKET_ERROR)
FORWARD(int, setsockopt, (SOCKET s, int l, int o, const char *a, int n), (s,l,o,a,n), SOCKET_ERROR)
FORWARD(int, shutdown, (SOCKET s, int how), (s,how), SOCKET_ERROR)
FORWARD(int, WSCEnumProtocols, (LPINT ids, LPWSAPROTOCOL_INFOW info, LPDWORD length, LPINT error), (ids,info,length,error), SOCKET_ERROR)
FORWARD(int, WSAStringToAddressA, (LPSTR text, INT family, LPWSAPROTOCOL_INFOA info, LPSOCKADDR address, LPINT length), (text,family,info,address,length), SOCKET_ERROR)
FORWARD(int, WSAAddressToStringA, (LPSOCKADDR address, DWORD length, LPWSAPROTOCOL_INFOA info, LPSTR text, LPDWORD size), (address,length,info,text,size), SOCKET_ERROR)

int WSAAPI PerlNT3_WSAGetLastError(void)
{
    typedef int (WSAAPI *fn)(void);
    fn native = (fn)resolve("WSAGetLastError");
    return native ? native() : GetLastError();
}

void WSAAPI PerlNT3_WSASetLastError(int error) { socket_error(error); }

int WSAAPI PerlNT3_WSAStartup(WORD requested, LPWSADATA data)
{
    typedef int (WSAAPI *fn)(WORD, LPWSADATA);
    fn native = (fn)resolve("WSAStartup");
    int result;
    if (!native) return WSASYSNOTREADY;
    result = native(requested,data);
    if (result == WSAVERNOTSUPPORTED && version == 1 && LOBYTE(requested)>1)
        result = native(MAKEWORD(1,1),data);
    return result;
}

SOCKET WSAAPI PerlNT3_WSASocketA(int af, int type, int protocol, LPWSAPROTOCOL_INFOA info, GROUP group, DWORD flags)
{
    typedef SOCKET (WSAAPI *fn)(int,int,int,LPWSAPROTOCOL_INFOA,GROUP,DWORD);
    fn native = (fn)resolve("WSASocketA");
    if (native) return native(af,type,protocol,info,group,flags);
    if (info || group || flags) { socket_error(WSAEOPNOTSUPP); return INVALID_SOCKET; }
    if (af != AF_INET) { socket_error(WSAEAFNOSUPPORT); return INVALID_SOCKET; }
    return PerlNT3_socket(af,type,protocol);
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved)
{
    (void)module; (void)reason; (void)reserved;
    return TRUE;
}
