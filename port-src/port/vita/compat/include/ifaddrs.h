// PS Vita: no interface list; LAN discovery finds nothing.
#pragma once
#include <sys/socket.h>
struct ifaddrs {
    struct ifaddrs *ifa_next;
    char *ifa_name;
    unsigned int ifa_flags;
    struct sockaddr *ifa_addr;
    struct sockaddr *ifa_netmask;
    struct sockaddr *ifa_broadaddr;
    void *ifa_data;
};
#ifdef __cplusplus
extern "C" {
#endif
static inline int getifaddrs(struct ifaddrs **list) { *list = 0; return -1; }
static inline void freeifaddrs(struct ifaddrs *) {}
#ifdef __cplusplus
}
#endif
