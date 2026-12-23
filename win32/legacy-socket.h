/* Keep native IPv6/address conversion where available; use the existing
 * Winsock address conversion APIs on older systems. */
static int
PerlLegacyInetPton(int family, const char *source, void *target)
{
    typedef INT (WSAAPI *native_type)(INT, PCSTR, PVOID);
    native_type native = (native_type)GetProcAddress(GetModuleHandleA("ws2_32.dll"), "inet_pton");
    struct sockaddr_storage address;
    int size = sizeof(address);
    if (native)
        return native(family, source, target);
#ifdef PERL_WINDOWS_NT3
    if (family == AF_INET) {
        unsigned char bytes[4];
        const char *cursor = source;
        int part;
        for (part=0;part<4;part++) {
            const char *first = cursor;
            unsigned int value = 0;
            while (*cursor >= '0' && *cursor <= '9') {
                value = value*10 + *cursor++ - '0';
                if (value > 255) return 0;
            }
            if (cursor == first || (cursor-first > 1 && *first == '0')) return 0;
            bytes[part] = value;
            if (part < 3) { if (*cursor++ != '.') return 0; }
            else if (*cursor) return 0;
        }
        memcpy(target,bytes,sizeof(bytes));
        return 1;
    }
    if (!GetModuleHandleA("ws2_32.dll")) { WSASetLastError(WSAEAFNOSUPPORT); return -1; }
#endif

    memset(&address, 0, sizeof(address));
    address.ss_family = family;
    if (family != AF_INET && family != AF_INET6) {
        WSASetLastError(WSAEAFNOSUPPORT);
        return -1;
    }
    if (WSAStringToAddressA((char *)source, family, NULL, (struct sockaddr *)&address, &size))
        return 0;
    if (family == AF_INET)
        memcpy(target, &((struct sockaddr_in *)&address)->sin_addr, sizeof(struct in_addr));
    else
        memcpy(target, &((struct sockaddr_in6 *)&address)->sin6_addr, sizeof(struct in6_addr));
    return 1;
}

static const char *
PerlLegacyInetNtop(int family, const void *source, char *target, size_t size)
{
    typedef PCSTR (WSAAPI *native_type)(INT, const VOID *, PSTR, size_t);
    native_type native = (native_type)GetProcAddress(GetModuleHandleA("ws2_32.dll"), "inet_ntop");
    struct sockaddr_storage address;
    DWORD length = size;
    if (native)
        return native(family, source, target, size);
#ifdef PERL_WINDOWS_NT3
    if (family == AF_INET) {
        const unsigned char *bytes = source;
        char text[16];
        size_t required;
        my_snprintf(text,sizeof(text),"%u.%u.%u.%u",bytes[0],bytes[1],bytes[2],bytes[3]);
        required = strlen(text)+1;
        if (size < required) { WSASetLastError(WSAEFAULT); return NULL; }
        memcpy(target,text,required);
        return target;
    }
    if (!GetModuleHandleA("ws2_32.dll")) { WSASetLastError(WSAEAFNOSUPPORT); return NULL; }
#endif

    memset(&address, 0, sizeof(address));
    address.ss_family = family;
    if (family == AF_INET)
        memcpy(&((struct sockaddr_in *)&address)->sin_addr, source, sizeof(struct in_addr));
    else if (family == AF_INET6)
        memcpy(&((struct sockaddr_in6 *)&address)->sin6_addr, source, sizeof(struct in6_addr));
    else {
        WSASetLastError(WSAEAFNOSUPPORT);
        return NULL;
    }
    if (WSAAddressToStringA((struct sockaddr *)&address,
                          family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6),
                          NULL, target, &length))
        return NULL;
    return target;
}
#define inet_pton PerlLegacyInetPton
#define inet_ntop PerlLegacyInetNtop
