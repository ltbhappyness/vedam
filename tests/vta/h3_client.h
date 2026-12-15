/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTA_H3_CLIENT_H
#define VTA_H3_CLIENT_H

#include <stddef.h>

/**
 * @brief Post one Connect request over HTTP/3 and read the response.
 *
 * @param[in]  host      Numeric host
 * @param[in]  port      UDP port
 * @param[in]  path      Request path, including the leading slash
 * @param[in]  body      Request body
 * @param[in]  body_len  Length of @p body
 * @param[in]  trust_pem PEM file the client trusts
 * @param[out] http_status Response status
 * @param[out] out       Response body
 * @param[in]  out_cap   Size of @p out
 * @param[out] out_len   Bytes written to @p out
 * @return 0 when a response was read, -1 on failure.
 */
int h3_post(const char *host, unsigned port, const char *path, const unsigned char *body,
            size_t body_len, const char *trust_pem, int *http_status, unsigned char *out,
            size_t out_cap, size_t *out_len);

#endif /* VTA_H3_CLIENT_H */
