/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/addr.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>

enum { ADDR_HOST_MAX = 128 };

/**
 * @brief Copy @p n bytes and NUL-terminate.
 *
 * @param[out] dst Destination
 * @param[in]  cap Size of @p dst
 * @param[in]  src Source bytes
 * @param[in]  n   Byte count
 * @return 1 when the copy fits, 0 when it does not.
 */
static int copy_span(char *dst, size_t cap, const char *src, size_t n)
{
    if (n >= cap) {
        return 0;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
    return 1;
}

/**
 * @brief Non-zero when @p host is localhost, 127.0.0.0/8, or [::1].
 *
 * @param[in] host Host with no port
 * @return Non-zero when @p host is loopback.
 */
static int host_loopback(const char *host)
{
    struct in_addr v4;
    struct in6_addr v6;
    unsigned char one[16];
    const unsigned char *octets;

    if (host == NULL || host[0] == '\0') {
        return 0;
    }
    if (strcmp(host, "localhost") == 0) {
        return 1;
    }
    if (inet_pton(AF_INET, host, &v4) == 1) {
        octets = (const unsigned char *)&v4.s_addr;
        return octets[0] == 127;
    }
    if (inet_pton(AF_INET6, host, &v6) == 1) {
        memset(one, 0, sizeof(one));
        one[15] = 1;
        return memcmp(&v6, one, sizeof(one)) == 0;
    }
    return 0;
}

/**
 * @brief Write the host part of @p address into @p host. A numeric port is dropped.
 *
 * @param[in]  address Address string
 * @param[out] host    Host buffer
 * @param[in]  cap     Size of @p host
 * @return 1 when a host was written, 0 when @p address is not usable.
 */
static int host_part(const char *address, char *host, size_t cap)
{
    const char *end;
    const char *colon;
    const char *p;
    size_t n;

    if (address[0] == '[') {
        end = strchr(address, ']');
        if (end == NULL || end == address + 1) {
            return 0;
        }
        if (end[1] != '\0' && end[1] != ':') {
            return 0;
        }
        return copy_span(host, cap, address + 1, (size_t)(end - (address + 1)));
    }
    colon = strrchr(address, ':');
    if (colon != NULL && strchr(address, ':') == colon) {
        p = colon + 1;
        while (*p >= '0' && *p <= '9') {
            p++;
        }
        if (*p == '\0') {
            n = (size_t)(colon - address);
            return copy_span(host, cap, address, n);
        }
    }
    n = strlen(address);
    return copy_span(host, cap, address, n);
}

/**
 * @brief Non-zero when @p address names this machine only.
 *
 * True for 127.0.0.0/8, [::1], localhost, and any "unix:" address. The port is ignored.
 *
 * @param[in] address Address string, or NULL
 * @return Non-zero when the address is loopback.
 */
int vti_addr_loopback(const char *address)
{
    char host[ADDR_HOST_MAX];

    if (address == NULL || address[0] == '\0') {
        return 0;
    }
    if (strncmp(address, "unix:", 5) == 0) {
        return 1;
    }
    if (host_part(address, host, sizeof(host)) == 0) {
        return 0;
    }
    return host_loopback(host);
}
