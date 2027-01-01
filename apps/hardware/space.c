// The two things about a computer that are in no file: the free room of a mounted drive and the network addresses.
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/statvfs.h>

// Bytes that an ordinary user can still fill, or -1.
int64_t bloody_hw_free(const uint8_t *path, uint64_t len) {
    char p[4096];
    struct statvfs v;
    if (len == 0 || len >= sizeof p) return -1;
    memcpy(p, path, len);
    p[len] = 0;
    if (statvfs(p, &v) || v.f_blocks == 0) return -1;
    return (int64_t)((uint64_t)v.f_bavail * v.f_frsize);
}

// Lines of `name address`. Returns how many bytes were written.
uint64_t bloody_hw_addresses(uint8_t *out, uint64_t cap) {
    struct ifaddrs *all = NULL;
    uint64_t n = 0;
    if (getifaddrs(&all)) return 0;
    for (struct ifaddrs *a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || (a->ifa_addr->sa_family != AF_INET && a->ifa_addr->sa_family != AF_INET6)) continue;
        char host[NI_MAXHOST], line[NI_MAXHOST + IF_NAMESIZE + 4];
        socklen_t size = a->ifa_addr->sa_family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
        if (getnameinfo(a->ifa_addr, size, host, sizeof host, NULL, 0, NI_NUMERICHOST)) continue;
        host[strcspn(host, "%")] = 0;
        int k = snprintf(line, sizeof line, "%s %s\n", a->ifa_name, host);
        if (k <= 0 || (size_t)k >= sizeof line || n + (uint64_t)k > cap) continue;
        memcpy(out + n, line, (size_t)k);
        n += (uint64_t)k;
    }
    freeifaddrs(all);
    return n;
}
