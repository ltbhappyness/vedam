/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "connect.h"

#include "vti/codec.h"

#include <stdio.h>
#include <string.h>

/**
 * @brief Write a JSON error body with only a code field.
 *
 * @param[out] resp Response to fill
 * @param[in]  http HTTP status
 * @param[in]  code Code string, already safe to embed
 */
static void json_error(struct connect_resp *resp, int http, const char *code)
{
    int n;

    resp->http_status = http;
    resp->content_type = "application/json";
    resp->extra_name = NULL;
    resp->extra_value = NULL;
    n = snprintf((char *)resp->out, sizeof(resp->out), "{\"code\":\"%s\"}", code);
    resp->out_len = n > 0 ? (size_t)n : 0;
    resp->out_off = 0;
}

/**
 * @brief Apply the Connect checks, then serve the path.
 *
 * @param[in]  req  One request gathered by the HTTP session
 * @param[out] resp Response status, headers, and body
 * @param[in,out] mem Connection codec memory
 */
void connect_serve(const struct connect_req *req, struct connect_resp *resp,
                   struct vti_codec_mem *mem)
{
    v_status_t overall = V_STATUS_FAILURE;
    v_status_t st;

    memset(resp, 0, sizeof(*resp));
    if (req == NULL || resp == NULL || mem == NULL) {
        return;
    }
    if (req->is_post == 0) {
        resp->http_status = 405;
        resp->extra_name = "allow";
        resp->extra_value = "POST";
        return;
    }
    if (req->ct_proto == 0) {
        resp->http_status = 415;
        resp->extra_name = "accept-post";
        resp->extra_value = "application/proto";
        return;
    }
    if (req->bad_version != 0) {
        json_error(resp, 400, "invalid_argument");
        return;
    }
    if (req->bad_encoding != 0) {
        json_error(resp, 501, "unimplemented");
        resp->extra_name = "accept-encoding";
        resp->extra_value = "identity";
        return;
    }
    if (req->too_large != 0) {
        json_error(resp, 429, "resource_exhausted");
        return;
    }
    st = vti_codec_serve_path(req->path, req->body_len != 0 ? req->body : NULL, req->body_len,
                              resp->out, sizeof(resp->out), &resp->out_len, &overall, mem);
    if (st == V_STATUS_SUCCESS) {
        resp->http_status = 200;
        resp->content_type = "application/proto";
        resp->out_off = 0;
        return;
    }
    if (st == V_STATUS_NOT_IMPLEMENTED) {
        json_error(resp, 501, "unimplemented");
        return;
    }
    if (st == V_STATUS_INVALID_PARAMETER) {
        json_error(resp, 400, "invalid_argument");
        return;
    }
    if (st == V_STATUS_TRY_AGAIN) {
        json_error(resp, 429, "resource_exhausted");
        return;
    }
    json_error(resp, 500, "internal");
}
