/* Stand-ins for what wolfSSL's wolfio.c, wc_port.c and ssl.c refer to (from the ZSNES-N Win32s build). The program
   links WSOCK32 only, because Win32s and Windows NT 3.1 have no WS2_32. */
#include <string.h>

/* inet_pton for IPv4 only: Winsock 1.1 has no IPv6, so an IPv6 address is never valid here. */
int VnkVC6InetPton(int family, const char *src, void *dst)
{
    unsigned char address[4];
    int part;
    if (family != 2) return 0;
    for (part = 0; part < 4; ++part) {
        unsigned value = 0;
        int digits = 0;
        while (*src >= '0' && *src <= '9') {
            if (digits && value == 0) return 0;
            value = value * 10 + (unsigned)(*src++ - '0');
            if (++digits > 3 || value > 255) return 0;
        }
        if (!digits) return 0;
        address[part] = (unsigned char)value;
        if (part < 3 && *src++ != '.') return 0;
    }
    if (*src) return 0;
    memcpy(dst, address, 4);
    return 1;
}

/* Win32s has no threads and the single-threaded C runtime has no _beginthread. wolfSSL's wc_port.c
   refers to them for its thread helpers, which netplay never calls. */
unsigned long _beginthread(void (*start)(void *), unsigned stack, void *arg)
{
    (void)start; (void)stack; (void)arg;
    return (unsigned long)-1;
}

unsigned long _beginthreadex(void *security, unsigned stack, unsigned (__stdcall *start)(void *), void *arg, unsigned flags, unsigned *id)
{
    (void)security; (void)stack; (void)start; (void)arg; (void)flags; (void)id;
    return 0;
}

/* wolfSSL's compiler barrier (win32s/wolf-barrier.h): an opaque call, so VC6 keeps the stores around it. */
void __cdecl W32sWolfBarrier(const void *memory)
{
    (void)memory;
}
