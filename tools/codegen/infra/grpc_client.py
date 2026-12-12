# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Build the gRPC client table and the service subclasses from the class model."""

from __future__ import annotations

from .model import Model, Package, VClass


def _service_methods(cls: VClass, pkg: Package) -> tuple[list[dict], list[dict]]:
    """Split one class into unary calls and stream replies."""
    unary: list[dict] = []
    streams: list[dict] = []
    for cv in cls.rpc_verbs:
        item = {
            "method": cv.verb.method,
            "path": f"/{pkg.full_service}/{cv.verb.method}",
            "verb": cv.verb.name,
        }
        if cv.stream:
            streams.append(item)
        else:
            unary.append(item)
    return unary, streams


def grpc_client_table(model: Model) -> dict:
    """Return members, includes, one slot per class id and verb, and services."""
    class_count = model.class_id_max + 1
    verb_count = len(model.verbs)
    slots: list[list[dict | None]] = [[None for _ in range(verb_count)] for _ in range(class_count)]
    members = []
    headers = []
    calls = []
    services = []
    for cls in model.classes:
        pkg = next(item for item in cls.packages if item.major == cls.latest.major)
        stub = f"vedam::{cls.name}::v{pkg.major}::{pkg.service}::Stub"
        members.append({"member": cls.name, "stub": stub})
        headers.append(f"api/vti/vedam/{cls.name}/v{pkg.major}/{cls.name}.grpc.pb.h")
        unary, streams = _service_methods(cls, pkg)
        services.append(
            {
                "member": cls.name,
                "impl": f"{pkg.service}Impl",
                "base": f"vedam::{cls.name}::v{pkg.major}::{pkg.service}::Service",
                "unary": unary,
                "streams": streams,
            }
        )
        for cv in cls.rpc_verbs:
            if cv.stream:
                continue
            fn = f"call_{cls.name}_{cv.verb.name}"
            call = {"fn": fn, "member": cls.name, "method": cv.verb.method}
            slots[cls.id][cv.verb.index] = call
            calls.append(call)
    rows = []
    for row in slots:
        rows.append(["nullptr" if slot is None else slot["fn"] for slot in row])
    return {
        "class_count": class_count,
        "verb_count": verb_count,
        "members": members,
        "headers": headers,
        "calls": calls,
        "rows": rows,
        "services": services,
    }
