/* Winsock 2 ABI types added to the Platform SDK after VC6. Both optional
   address functions are still looked up at run time on the target OS. */
#ifndef ZSNES_VC6_NETTYPES_H
#define ZSNES_VC6_NETTYPES_H
typedef struct addrinfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    size_t ai_addrlen;
    char *ai_canonname;
    struct sockaddr *ai_addr;
    struct addrinfo *ai_next;
} ADDRINFOA, *PADDRINFOA;
struct sockaddr_storage {
    short ss_family;
    char pad[6];
    __int64 alignment;
    char storage[112];
};
#endif
