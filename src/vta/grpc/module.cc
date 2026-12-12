/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "module.h"

extern "C" {
const struct vti_grpc_import *vti_grpc_imp = nullptr;
}

/**
 * @brief Store the import table and publish the gRPC operations.
 *
 * @param[in]  imp Callbacks into the process that loaded this module
 * @param[out] exp Operations this module serves
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER when the tables do not match.
 */
extern "C" __attribute__((visibility("default"))) v_status_t
vti_grpc_module_init(const struct vti_grpc_import *imp, struct vti_grpc_export *exp)
{
    if (imp == nullptr || exp == nullptr || imp->abi != VTI_GRPC_MODULE_ABI ||
        imp->serve_path == nullptr || imp->encode == nullptr || imp->decode == nullptr ||
        imp->ws_create == nullptr || imp->ws_destroy == nullptr) {
        return V_STATUS_INVALID_PARAMETER;
    }
    vti_grpc_imp = imp;
    exp->abi = VTI_GRPC_MODULE_ABI;
    exp->tcp_ops = &vti_grpc_tcp_table;
    exp->uds_ops = &vti_grpc_uds_table;
    exp->bound = vti_grpc_table_bound;
    exp->last_peer = vti_grpc_table_peer;
    return V_STATUS_SUCCESS;
}
