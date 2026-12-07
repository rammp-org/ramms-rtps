#!/usr/bin/env python3
"""Generate the Unreal structs for the rammp-rtps messages and services.

    python Scripts/generate_messages.py [--schema-tool PATH] [--schema PATH]

Runs ramms_rtps_schema (built by ThirdParty/build.ps1) to dump the rammp-rtps types as the
compiler sees them, keeps the dump in ThirdParty/rammp_schema.json (so a rammp-rtps bump shows
its type changes in review), and writes:

  Source/RammsRtps/Public/RammpMessages.h     UENUMs and USTRUCTs, Blueprint- and Python-visible
  Source/RammsRtps/Private/RammpMessages.cpp  their wire registration (FRammsRtpsCdr) and the
                                              message and service type names

Members keep their ROS names (snake_case), so JSON and Python see the message as ROS does.
Types Blueprint has are used as they are; the others widen, with the wire type registered
(uint32 -> int64 sent as uint32, std::array<T, N> -> TArray<T> sent as a T[N] array).
geometry_msgs' Point and Vector3 become FVector, Quaternion FQuat (doubles, in order).

Run it again after changing RAMMP_RTPS_REF in ThirdParty/versions.txt (and build.ps1). The
conformance test Ramms.Rtps.Cdr.Generated holds every generated struct to the native type.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

PLUGIN = Path(__file__).resolve().parent.parent
HEADER = PLUGIN / "Source/RammsRtps/Public/RammpMessages.h"
SOURCE = PLUGIN / "Source/RammsRtps/Private/RammpMessages.cpp"
SCHEMA = PLUGIN / "ThirdParty/rammp_schema.json"
TOOL = PLUGIN / "ThirdParty/install/Win64/bin/ramms_rtps_schema.exe"
VERSIONS = PLUGIN / "ThirdParty/versions.txt"

# geometry_msgs types Unreal already has, with the same members in the same order.
BUILTIN_STRUCTS = {
    "rammp::Point": "FVector",
    "rammp::Vector3": "FVector",
    "rammp::Quaternion": "FQuat",
}
BUILTIN_DEFAULTS = {"FVector": "FVector::ZeroVector", "FQuat": "FQuat::Identity"}

# (Unreal type, wire override or None) per primitive kind.
PRIMITIVES = {
    "bool": ("bool", None),
    "u8": ("uint8", None),
    "i8": ("int32", "I8"),
    "u16": ("int32", "U16"),
    "i16": ("int32", "I16"),
    "u32": ("int64", "U32"),
    "i32": ("int32", None),
    "u64": ("int64", "U64"),
    "i64": ("int64", None),
    "f32": ("float", None),
    "f64": ("double", None),
    "string": ("FString", None),
}
NUMERIC_DEFAULTS = {"bool": "false", "uint8": "0", "int32": "0", "int64": "0", "float": "0.0f", "double": "0.0"}

# Enumerator names a macro or Unreal reserves: suffixed with "_", shown under their own name.
RESERVED_ENUMERATORS = {"ERROR", "DELETE", "IN", "OUT", "TRUE", "FALSE", "NULL", "CONST", "NONE", "MAX", "MIN", "INFINITE"}
# Member names C++ or Unreal reserve: suffixed with "_".
RESERVED_MEMBERS = {"class", "default", "delete", "new", "operator", "private", "public", "protected", "register",
                    "template", "this", "typename", "union", "virtual", "volatile", "auto", "char", "int", "float",
                    "double", "long", "short", "signed", "unsigned", "void", "bool", "const", "enum", "struct"}


def short(cpp: str) -> str:
    return cpp.split("::")[-1]


def struct_name(cpp: str) -> str:
    return BUILTIN_STRUCTS.get(cpp, "FRammp" + short(cpp))


def enum_name(cpp: str) -> str:
    return "ERammp" + short(cpp)


def message_types(m: dict) -> list[str]:
    """A message's distinct DDS type names, in topic order."""
    return list(dict.fromkeys(t["dds_type"] for t in m["topics"]))


def member(name: str) -> str:
    return name + "_" if name in RESERVED_MEMBERS else name


class Generator:
    def __init__(self, schema: dict):
        self.schema = schema
        self.enums = {e["cpp"]: e for e in schema["enums"]}
        self.blueprint_enums = {cpp for cpp, e in self.enums.items() if e["underlying"]["kind"] == "u8"}

    def field_type(self, t: dict) -> tuple[str, str | None, int, str]:
        """(Unreal type, wire override, fixed length or 0, default value or "")."""
        kind = t["kind"]
        if kind in PRIMITIVES:
            ue, wire = PRIMITIVES[kind]
            return ue, wire, 0, NUMERIC_DEFAULTS.get(ue, "")
        if kind == "enum":
            if t["cpp"] in self.blueprint_enums:
                first = self.enums[t["cpp"]]["values"][0][0]
                return enum_name(t["cpp"]), None, 0, f"{enum_name(t['cpp'])}::{self.enumerator(first)}"
            return self.field_type(t["underlying"])  # an enum Blueprint cannot hold: its integer
        if kind == "struct":
            ue = struct_name(t["cpp"])
            return ue, None, 0, BUILTIN_DEFAULTS.get(ue, "")
        if kind in ("sequence", "array"):
            inner, wire, fixed, _ = self.field_type(t["element"])
            if fixed or t["element"]["kind"] in ("sequence", "array"):
                raise SystemExit(f"nested collections are not supported: {t}")
            return f"TArray<{inner}>", wire, (t["size"] if kind == "array" else 0), ""
        raise SystemExit(f"unknown kind {kind}")

    @staticmethod
    def enumerator(name: str) -> str:
        return name + "_" if name.upper() in RESERVED_ENUMERATORS else name

    def header(self, provenance: str) -> str:
        out = [
            "// Copyright (c) 2026 RAMMP. MIT License.",
            "//",
            "// GENERATED by Scripts/generate_messages.py from ThirdParty/rammp_schema.json: do not edit.",
            f"// {provenance}",
            "//",
            "// The RAMMP robots' RTPS messages and service types as Unreal structs, for the RTPS",
            "// Publisher / Subscriber / Service components, Blueprint and Python. Members keep their",
            "// ROS names. FRammsRtpsCdr encodes each exactly as the robots' own C++ does (rammp-rtps,",
            "// espp's cdr): the test Ramms.Rtps.Cdr.Generated holds them to it.",
            "",
            "#pragma once",
            "",
            '#include "CoreMinimal.h"',
            '#include "RammpMessages.generated.h"',
            "",
        ]
        for cpp in self.blueprint_enums_in_order():
            e = self.enums[cpp]
            out.append(f"/** {cpp} */")
            out.append("UENUM(BlueprintType)")
            out.append(f"enum class {enum_name(cpp)} : uint8")
            out.append("{")
            for label, value in e["values"]:
                ident = self.enumerator(label)
                meta = f' UMETA(DisplayName = "{label}")' if ident != label else ""
                out.append(f"\t{ident} = {value}{meta},")
            out.append("};")
            out.append("")
        messages = {m["cpp"]: m for m in self.schema["messages"]}
        services_by_type = {}
        for s in self.schema["services"]:
            services_by_type[s["request"]] = ("request", s)
            services_by_type[s["response"]] = ("response", s)
        for s in self.schema["structs"]:
            cpp = s["cpp"]
            if cpp in BUILTIN_STRUCTS:
                continue
            name = struct_name(cpp)
            doc = [cpp]
            if cpp in messages:
                m = messages[cpp]
                types = message_types(m)
                names = [t["name"] for t in m["topics"]]
                if len(types) == 1:
                    doc.append(f"DDS type {types[0]}")
                else:
                    doc.append("DDS type per topic: " + ", ".join(f"{t['name']} {t['dds_type']}" for t in m["topics"]))
                doc.append("topic " + ", ".join(names) if len(names) <= 2 else f"topics {names[0]} and {len(names) - 1} more")
            if cpp in services_by_type:
                role, svc = services_by_type[cpp]
                doc.append(f"the {role} of service {svc['name']} ({svc['dds_type']})")
            out.append("/** " + "; ".join(doc) + ". */")
            out.append("USTRUCT(BlueprintType)")
            out.append(f"struct RAMMSRTPS_API {name}")
            out.append("{")
            out.append("\tGENERATED_BODY()")
            fixed_inits = []
            for f in s["fields"]:
                ue, wire, fixed, default = self.field_type(f["type"])
                out.append("")
                notes = []
                if wire:
                    notes.append(f"{wire.lower()} on the wire")
                if fixed:
                    notes.append(f"{fixed} elements on the wire")
                    fixed_inits.append((member(f["name"]), fixed))
                if notes:
                    out.append(f"\t/** {'; '.join(notes)}. */")
                out.append('\tUPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RAMMP")')
                out.append(f"\t{ue} {member(f['name'])}" + (f" = {default};" if default else ";"))
            if fixed_inits:
                out.append("")
                out.append(f"\t{name}()")
                out.append("\t{")
                for field, n in fixed_inits:
                    out.append(f"\t\t{field}.SetNumZeroed({n});")
                out.append("\t}")
            out.append("};")
            out.append("")
        out.append("/** Registers the structs above with FRammsRtpsCdr (wire types, fixed lengths) and their message and")
        out.append(" *  service type names; the module calls it at startup. */")
        out.append("RAMMSRTPS_API void RammsRtpsRegisterRammpMessages();")
        out.append("")
        out.append("/** Every generated struct and the rammp-rtps type it mirrors (\"rammp::Odometry\"), for the conformance test. */")
        out.append("RAMMSRTPS_API TArray<TPair<UScriptStruct*, FString>> RammsRtpsRammpStructs();")
        out.append("")
        return "\n".join(out)

    def blueprint_enums_in_order(self) -> list[str]:
        return [e["cpp"] for e in self.schema["enums"] if e["cpp"] in self.blueprint_enums]

    def source(self, provenance: str) -> str:
        out = [
            "// Copyright (c) 2026 RAMMP. MIT License.",
            "//",
            "// GENERATED by Scripts/generate_messages.py from ThirdParty/rammp_schema.json: do not edit.",
            f"// {provenance}",
            "",
            '#include "RammpMessages.h"',
            "",
            '#include "RammsRtpsCdr.h"',
            "",
            "void RammsRtpsRegisterRammpMessages()",
            "{",
        ]
        for s in self.schema["structs"]:
            cpp = s["cpp"]
            if cpp in BUILTIN_STRUCTS:
                continue
            name = struct_name(cpp)
            lines = []
            for f in s["fields"]:
                _, wire, fixed, _ = self.field_type(f["type"])
                if wire:
                    lines.append(f'\tFRammsRtpsCdr::SetFieldWire({name}::StaticStruct(), TEXT("{member(f["name"])}"), ERammsRtpsWire::{wire});')
                if fixed:
                    lines.append(f'\tFRammsRtpsCdr::SetFieldFixedLength({name}::StaticStruct(), TEXT("{member(f["name"])}"), {fixed});')
            out.extend(lines)
        out.append("")
        for m in self.schema["messages"]:
            # One type name for the struct when its topics agree; a message whose topics differ (SeatCommand's legacy
            # and ROS topics) resolves by topic only.
            types = message_types(m)
            type_name = types[0] if len(types) == 1 else ""
            topic = m["topics"][0]["name"] if len(m["topics"]) == 1 else ""
            name = struct_name(m["cpp"])
            out.append(f'\tFRammsRtpsMessageTypes::Register({name}::StaticStruct(), TEXT("{type_name}"), TEXT("{topic}"));')
            for t in m["topics"]:
                out.append(f'\tFRammsRtpsMessageTypes::RegisterTopic({name}::StaticStruct(), TEXT("{t["name"]}"), TEXT("{t["dds_type"]}"));')
        out.append("")
        for s in self.schema["services"]:
            out.append(
                f'\tFRammsRtpsServiceTypes::Register({struct_name(s["request"])}::StaticStruct(), {struct_name(s["response"])}::StaticStruct(), '
                f'TEXT("{s["name"]}"), TEXT("{s["dds_type"]}"));'
            )
        out.append("}")
        out.append("")
        out.append("TArray<TPair<UScriptStruct*, FString>> RammsRtpsRammpStructs()")
        out.append("{")
        out.append("\treturn {")
        for s in self.schema["structs"]:
            if s["cpp"] in BUILTIN_STRUCTS:
                continue
            out.append(f'\t\t{{ {struct_name(s["cpp"])}::StaticStruct(), TEXT("{s["cpp"]}") }},')
        out.append("\t};")
        out.append("}")
        out.append("")
        return "\n".join(out)


def provenance() -> str:
    refs = {}
    for line in VERSIONS.read_text(encoding="utf-8").splitlines():
        if "=" in line and not line.lstrip().startswith("#"):
            key, value = line.split("=", 1)
            refs[key.strip()] = value.strip()
    return f"rammp-rtps {refs.get('RAMMP_RTPS_REF', '?')[:12]}, espp {refs.get('ESPP_REF', '?')[:12]}."


def write(path: Path, text: str) -> None:
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(text, encoding="utf-8", newline="\n")
    os.replace(tmp, path)
    print(f"wrote {path.relative_to(PLUGIN)}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--schema-tool", type=Path, default=TOOL, help="ramms_rtps_schema to run")
    parser.add_argument("--schema", type=Path, help="use this schema JSON instead of running the tool")
    args = parser.parse_args()

    if args.schema:
        text = args.schema.read_text(encoding="utf-8")
    else:
        if not args.schema_tool.exists():
            print(f"{args.schema_tool} is missing: run ThirdParty/build.ps1 first", file=sys.stderr)
            return 1
        text = subprocess.run([str(args.schema_tool)], check=True, capture_output=True, text=True, encoding="utf-8").stdout
    # Parse and generate before anything is written: a broken dump must not replace the reviewed schema (or leave the
    # header and source half updated).
    schema = json.loads(text)
    gen = Generator(schema)
    note = provenance()
    header = gen.header(note)
    source = gen.source(note)
    if not args.schema:
        write(SCHEMA, text)
    write(HEADER, header)
    write(SOURCE, source)
    return 0


if __name__ == "__main__":
    sys.exit(main())
