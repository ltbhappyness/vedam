# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Read init_schema.yaml and build the C struct and descriptor table."""

from __future__ import annotations

import pathlib

from .schema import SchemaError, load_yaml

_SCALAR = {
    "bool": ("vbool_t", "VPARAM_BOOL", 0, 1),
    "u16": ("vuint16_t", "VPARAM_U16", 0, 65535),
    "u32": ("vuint32_t", "VPARAM_U32", 0, 4294967295),
    "u64": ("vuint64_t", "VPARAM_U64", 0, 2**63 - 1),
    "i32": ("vint32_t", "VPARAM_I32", -2147483648, 2147483647),
    "i64": ("vint64_t", "VPARAM_I64", -9223372036854775808, 9223372036854775807),
    "text": ("char", "VPARAM_TEXT", 0, 0),
}

_FIELD_KEYS = {
    "name",
    "kind",
    "description",
    "fields",
    "vedam",
    "max_len",
    "min",
    "max",
    "default",
    "values",
    "max_count",
    "element",
}
_ELEMENT_KEYS = {"kind", "fields", "description"}


def _c_string(text: str) -> str:
    escaped = text.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def _require(cond: bool, message: str) -> None:
    if not cond:
        raise SchemaError(message)


def _check_keys(raw: dict, allowed: set[str], where: str) -> None:
    extra = set(raw) - allowed
    _require(not extra, f"{where}: unknown keys {sorted(extra)}")


class _Build:
    def __init__(self) -> None:
        self.blocks: list[dict] = []
        self.values: list[dict] = []
        self.struct_lines: list[str] = []

    def struct(self, fields: list[dict], indent: int) -> None:
        pad = " " * indent
        for field in fields:
            if field["kind"] == "object":
                self.struct_lines.append(f"{pad}struct {{")
                self.struct(field["fields"], indent + 4)
                self.struct_lines.append(f"{pad}}} {field['name']};")
            elif field["kind"] == "array":
                self.struct_lines.append(f"{pad}struct {{")
                self.struct(field["element"]["fields"], indent + 4)
                self.struct_lines.append(f"{pad}}} {field['name']}[{field['max_count']}];")
                self.struct_lines.append(f"{pad}vuint32_t {field['name']}_count;")
            else:
                self.struct_lines.append(f"{pad}{field['c_decl']};")

    def add_block(self, path: list[str], rows: list[str]) -> str:
        name = "init_fields_" + ("_".join(path) if path else "root")
        self.blocks.append({"name": name, "rows": rows})
        return name


def _parse_scalar(raw: dict, where: str) -> dict:
    vedam = raw.get("vedam")
    _require(vedam in _SCALAR, f"{where}: vedam must be one of {sorted(_SCALAR)}")
    c_type, kind, type_min, type_max = _SCALAR[vedam]
    values = raw.get("values")
    if values is not None:
        _require(
            isinstance(values, list) and values and all(isinstance(v, str) for v in values),
            f"{where}: values must be a list of names",
        )
        _require(vedam == "text", f"{where}: values belong on a text scalar")
    default = raw.get("default", None)
    _require("default" in raw, f"{where}: a scalar needs a default")
    number = 0
    text = None
    stored = kind
    decl = f"{c_type} {raw['name']}"
    min_v = raw.get("min", type_min)
    max_v = raw.get("max", type_max)
    max_len = int(raw.get("max_len", 0))
    if values is not None:
        _require(isinstance(default, str) and default in values, f"{where}: default is not a value")
        number = values.index(default)
        stored = "VPARAM_U32"
        decl = f"vuint32_t {raw['name']}"
        min_v = 0
        max_v = len(values) - 1
        max_len = 0
    elif vedam == "text":
        _require(isinstance(default, str), f"{where}: text default must be a string")
        _require(max_len > 0, f"{where}: text needs max_len")
        _require(len(default) < max_len, f"{where}: default does not fit max_len")
        text = default
        decl = f"char {raw['name']}[{max_len}]"
        min_v = 0
        max_v = 0
    elif vedam == "bool":
        _require(isinstance(default, bool), f"{where}: bool default must be true or false")
        number = 1 if default else 0
        min_v = 0
        max_v = 1
    else:
        _require(isinstance(default, int) and not isinstance(default, bool), f"{where}: integer default")
        _require(isinstance(min_v, int) and isinstance(max_v, int), f"{where}: min and max must be integers")
        _require(min_v <= default <= max_v, f"{where}: default is outside min and max")
        _require(type_min <= min_v and max_v <= type_max, f"{where}: min or max exceeds the vedam type")
        number = default
    return {
        "kind": "scalar",
        "name": raw["name"],
        "c_decl": decl,
        "vedam": stored,
        "min": int(min_v),
        "max": int(max_v),
        "max_len": max_len,
        "number": int(number),
        "text": text,
        "values": list(values) if values else None,
    }


def _parse_field(raw: dict, where: str) -> dict:
    _require(isinstance(raw, dict), f"{where}: field must be a map")
    _check_keys(raw, _FIELD_KEYS, where)
    name = raw.get("name")
    kind = raw.get("kind")
    _require(isinstance(name, str) and name.isidentifier(), f"{where}: name must be an identifier")
    if kind == "scalar":
        return _parse_scalar(raw, where)
    if kind == "object":
        children = raw.get("fields")
        _require(isinstance(children, list) and children, f"{where}: object needs fields")
        return {
            "kind": "object",
            "name": name,
            "fields": [_parse_field(child, f"{where}.{name}") for child in children],
        }
    if kind == "array":
        element = raw.get("element")
        max_count = raw.get("max_count")
        _require(isinstance(element, dict), f"{where}: array needs an element")
        _check_keys(element, _ELEMENT_KEYS, f"{where}.element")
        _require(element.get("kind") == "object", f"{where}: array element must be an object")
        _require(isinstance(max_count, int) and max_count > 0, f"{where}: max_count must be positive")
        children = element.get("fields")
        _require(isinstance(children, list) and children, f"{where}: element needs fields")
        return {
            "kind": "array",
            "name": name,
            "max_count": max_count,
            "element": {
                "fields": [_parse_field(child, f"{where}.{name}[]") for child in children],
            },
        }
    raise SchemaError(f"{where}: kind must be scalar, object, or array")


def _join(parts: list[str]) -> str:
    return ".".join(parts)


def _offset(path: str, parent: str | None) -> str:
    full = f"offsetof(struct init_params, {path})"
    if parent is None:
        return full
    return f"{full} - offsetof(struct init_params, {parent})"


def _row(build: _Build, field: dict, parent: str | None, path: str, child: str | None, count: int,
         elem_size: str, count_offset: str, has_count: int) -> str:
    values = "NULL"
    if field.get("values"):
        values = "init_values_" + path.replace(".", "_").replace("[0]", "")
        build.values.append({"name": values, "items": field["values"]})
    text = "NULL" if field.get("text") is None else _c_string(field.get("text") or "")
    if field["kind"] != "scalar":
        text = "NULL"
    lines = [
        "    {",
        f"        .name = {_c_string(field['name'])},",
        f"        .kind = VPARAM_KIND_{field['kind'].upper()},",
        f"        .vedam = {field.get('vedam', '0')},",
        f"        .offset = {_offset(path, parent)},",
        f"        .count_offset = {count_offset},",
        f"        .has_count = {has_count},",
        f"        .min = {field.get('min', 0)},",
        f"        .max = {field.get('max', 0)},",
        f"        .max_len = {field.get('max_len', 0)},",
        f"        .max_count = {field.get('max_count', 0)},",
        f"        .number_default = {field.get('number', 0)},",
        f"        .text_default = {text},",
        f"        .values = {values},",
        f"        .child = {child if child else 'NULL'},",
        f"        .child_count = {count},",
        f"        .elem_size = {elem_size},",
        "        .object_size = 0,",
        "    }",
    ]
    return "\n".join(lines)



def _walk_clean(build: _Build, fields: list[dict], parent_parts: list[str], element: bool) -> str:
    """Walk @p fields. @p element means these fields sit inside one array element."""
    rows: list[str] = []
    for field in fields:
        if element:
            base = parent_parts[0] + "[0]"
            if len(parent_parts) > 1:
                base = _join(parent_parts[:-1]) + "[0]." + parent_parts[-1]
            path = f"{base}.{field['name']}"
            parent_expr = base
        else:
            path = _join(parent_parts + [field["name"]]) if parent_parts else field["name"]
            parent_expr = _join(parent_parts) if parent_parts else None
        child_name = None
        child_count = 0
        elem_size = "0"
        count_offset = "0"
        has_count = 0
        stored = field
        if field["kind"] == "object":
            child_name = _walk_clean(build, field["fields"], parent_parts + [field["name"]], False)
            child_count = len(field["fields"])
        elif field["kind"] == "array":
            child_name = _walk_clean(build, field["element"]["fields"], parent_parts + [field["name"]], True)
            child_count = len(field["element"]["fields"])
            elem_size = f"sizeof(((struct init_params *)0)->{path}[0])"
            count_offset = _offset(f"{path}_count", parent_expr)
            has_count = 1
        rows.append(
            _row(
                build,
                stored,
                parent_expr,
                path,
                child_name,
                child_count,
                elem_size,
                count_offset,
                has_count,
            )
        )
    return build.add_block(parent_parts, rows)


def load_init_schema(root: pathlib.Path) -> dict:
    """Return template data for the settings struct and its descriptor."""
    path = root / "include/api/vi/init_schema.yaml"
    raw = load_yaml(path)
    _require(isinstance(raw, dict) and isinstance(raw.get("fields"), list), "init schema needs fields")
    _check_keys(raw, {"fields"}, "init schema")
    fields = [_parse_field(field, "field") for field in raw["fields"]]
    build = _Build()
    build.struct(fields, 4)
    root_name = _walk_clean(build, fields, [], False)
    root_count = len(fields)
    root_row = "\n".join(
        [
            "{",
            '    .name = "",',
            "    .kind = VPARAM_KIND_OBJECT,",
            "    .vedam = 0,",
            "    .offset = 0,",
            "    .count_offset = 0,",
            "    .has_count = 0,",
            "    .min = 0,",
            "    .max = 0,",
            "    .max_len = 0,",
            "    .max_count = 0,",
            "    .number_default = 0,",
            "    .text_default = NULL,",
            "    .values = NULL,",
            f"    .child = {root_name},",
            f"    .child_count = {root_count},",
            "    .elem_size = 0,",
            "    .object_size = sizeof(struct init_params),",
            "}",
        ]
    )
    return {
        "struct_lines": build.struct_lines,
        "value_lists": build.values,
        "blocks": build.blocks,
        "root_row": root_row,
    }
