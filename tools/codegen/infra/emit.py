# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Map shared Jinja templates to source-tree paths.

One template serves every class. The generator loops classes and fills {name}.
A per-package template also fills {major}, once per major in uuid_lines.
"""

from __future__ import annotations

EMIT = [
    ("c/vi_types.h.j2", "include/api/vi/types.h"),
    ("c/vi_vedam.h.j2", "include/api/vi/vedam.h"),
    ("c/vii_types.h.j2", "include/vii/types.h"),
    ("c/vii_meta.h.j2", "include/vii/meta.h"),
    ("c/classes.c.j2", "src/via/verb_rules.c"),
    ("c/class_uuid.h.j2", "include/vti/class_uuid.h"),
    ("cxx/struct_codec.cc.j2", "src/vta/struct_codec.cc"),
    ("c/init_params.h.j2", "src/core/init_params.h"),
    ("c/init_params.c.j2", "src/core/init_params.c"),
    ("cxx/grpc_client_table.h.j2", "src/vta/grpc/client_table.h"),
    ("cxx/grpc_client_table.cc.j2", "src/vta/grpc/client_table.cc"),
    ("cxx/grpc_services.h.j2", "src/vta/grpc/services_table.h"),
    ("cxx/grpc_services.cc.j2", "src/vta/grpc/services_table.cc"),
    ("proto/types.proto.j2", "proto/vedam/v1/types.proto"),
]

PER_CLASS = [
    ("c/class_vi.h.j2", "include/api/vi/class/{name}.h"),
    ("c/class_vii.h.j2", "include/vii/class/{name}.h"),
    ("c/class_va.c.j2", "src/va/{name}.c"),
    ("c/class_via.c.j2", "src/via/{name}.c"),
]

PER_PACKAGE = [
    ("proto/class.proto.j2", "proto/vedam/{name}/v{major}/{name}.proto"),
]
