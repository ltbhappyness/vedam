# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Turn the model into the context every template renders from."""

from __future__ import annotations

import pathlib

from .copyright import COPYRIGHT_C, GENERATED_C, GENERATED_PROTO
from .grpc_client import grpc_client_table
from .init_schema import load_init_schema
from .model import VEDAM_UUID_NS, Model, load_model, wrap
from .schema import VALUE_SLOT_BYTES


# The column limit in .clang-format, for code and for comments.
_C_COLUMNS = 100
# A star line inside an indented block is `     * `.
_STAR_PREFIX = "     * "


def status_rows(model: Model) -> list[dict]:
    return [
        {
            "ident": f"V_STATUS_{s['name']}",
            "value": str(s["value"]),
            "comment": s["comment"],
        }
        for s in model.status
    ]


def _wrap_trailing(prefix: str, comment: str) -> list[str] | None:
    """Wrap @p comment after @p prefix. A continuation lines up with `<`."""
    words = comment.split()
    if not words:
        return None
    # clang-format lines the next line up with `<`, two columns before the text.
    continuation = " " * (len(prefix) - 2)
    lines: list[str] = []
    index = 0
    while index < len(words):
        indent = prefix if not lines else continuation
        if len(indent + words[index]) > _C_COLUMNS:
            return None
        buf = indent + words[index]
        index += 1
        while index < len(words):
            nxt = buf + " " + words[index]
            room = _C_COLUMNS - 3 if index + 1 == len(words) else _C_COLUMNS
            if len(nxt) > room:
                break
            buf = nxt
            index += 1
        if index == len(words):
            if len(buf + " */") > _C_COLUMNS:
                return None
            buf += " */"
        lines.append(buf)
    return lines


def c_enumerator(name: str, value: object, comment: str) -> str:
    """One enumerator. The trailing comment stays on that line when it fits."""
    shown = str(value)
    same_line = _wrap_trailing(f"    {name} = {shown}, /**< ", comment)
    broken = _wrap_trailing(f"        {shown}, /**< ", comment)
    if broken is not None and (same_line is None or len(broken) < len(same_line)):
        return "\n".join([f"    {name} =", *broken])
    if same_line is not None:
        return "\n".join(same_line)
    return f"    {name} = {shown}, /**< {comment} */"


def c_doc_lines(text: str) -> list[str]:
    """Wrap one block-comment sentence so `     * ` plus the text fits in 100."""
    return wrap(text, _C_COLUMNS - len(_STAR_PREFIX))


def proto_status_lines(model: Model) -> list[str]:
    lines = []
    for i, name in enumerate(model.proto_status):
        if name == "UNSPECIFIED":
            lines.append(f"  STATUS_CODE_UNSPECIFIED = {i};")
        elif name == "OK":
            lines.append(f"  STATUS_OK = {i};")
        else:
            lines.append(f"  STATUS_{name} = {i};")
    return lines


def build_context(root: pathlib.Path) -> dict:
    model = load_model(root)
    return {
        "copyright_c": COPYRIGHT_C.rstrip("\n"),
        "generated_c": GENERATED_C.rstrip("\n"),
        "generated_proto": GENERATED_PROTO.rstrip("\n"),
        "model": model,
        "package": model.package,
        "kinds": model.kinds,
        "flags": model.flags,
        "verbs": model.verbs,
        "classes": model.classes,
        "structs": model.structs,
        "api_classes": model.api_classes,
        "class_id_max": model.class_id_max,
        "value_slot_bytes": VALUE_SLOT_BYTES,
        "status_rows": status_rows(model),
        "c_enumerator": c_enumerator,
        "c_doc_lines": c_doc_lines,
        "proto_status_lines": proto_status_lines(model),
        "init_schema": load_init_schema(root),
        "grpc_client": grpc_client_table(model),
        "vedam_uuid_ns_c_array": ", ".join(f"0x{b:02x}" for b in VEDAM_UUID_NS.bytes),
        "vedam_uuid_ns_proto_esc": "".join(f"\\x{b:02x}" for b in VEDAM_UUID_NS.bytes),
        "wrap": wrap,
    }
