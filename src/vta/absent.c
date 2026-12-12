/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/vti.h"

/**
 * @brief Close an absent carrier.
 *
 * @param[in] desc Transport descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t absent_close(vti_desc_t *desc)
{
    (void)desc;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Refuse to listen. The carrier was not opened.
 *
 * @param[in] desc    Transport descriptor
 * @param[in] address Listen address
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t absent_listen(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief Refuse to accept.
 *
 * @param[in]  desc   Listen descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t absent_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief Refuse to dial.
 *
 * @param[in] desc    Transport descriptor
 * @param[in] address Dial address
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t absent_connect(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief Refuse a call.
 *
 * @param[in]     desc Transport descriptor
 * @param[in,out] msg  Call message
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t absent_call(vti_desc_t *desc, vii_msg_t *msg)
{
    (void)desc;
    (void)msg;
    return V_STATUS_NOT_SUPPORTED;
}

const vti_ops_t vti_absent_ops = {
    .close = absent_close,
    .listen = absent_listen,
    .accept = absent_accept,
    .connect = absent_connect,
    .call = absent_call,
};
