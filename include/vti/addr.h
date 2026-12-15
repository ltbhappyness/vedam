/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_ADDR_H
#define VTI_ADDR_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Non-zero when @p address names this machine only.
 *
 * True for 127.0.0.0/8, [::1], localhost, and any "unix:" address. The port is ignored.
 *
 * @param[in] address Address string, or NULL
 * @return Non-zero when the address is loopback.
 */
int vti_addr_loopback(const char *address);

#ifdef __cplusplus
}
#endif

#endif /* VTI_ADDR_H */
