#!/usr/bin/env python3
"""Extract Kirikiri's compressed export table, retaining its exact stub types."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zlib


DISCRIMINATED_INTERFACES = {
    "iTVPBaseTransHandler": ("iTVPDivisibleTransHandler", "iTVPGiveUpdateTransHandler"),
}


def active_text(text):
    text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
    lines, disabled, stack = [], False, []
    for line in text.splitlines():
        if re.match(r"\s*#\s*(if|ifdef|ifndef)\b", line):
            stack.append(disabled)
            disabled = disabled or bool(re.match(r"\s*#\s*if\s+0\s*$", line))
        elif re.match(r"\s*#\s*endif\b", line):
            if stack:
                disabled = stack.pop()
        elif re.match(r"\s*#\s*else\b", line):
            if stack:
                disabled = stack[-1]
        elif not disabled:
            lines.append(line)
    return "\n".join(lines)


def class_sources(text):
    result = {}
    for match in re.finditer(r"\b(?:class|struct)\s+(\w+)\s*(?::([^;{}]+))?\s*\{", text):
        depth, end = 1, match.end()
        while depth and end < len(text):
            if text[end] == "{":
                depth += 1
            elif text[end] == "}":
                depth -= 1
            end += 1
        if depth:
            raise ValueError("unterminated class " + match[1])
        result[match[1]] = (match[2] or "", text[match.end():end - 1])
    return result


def method_key(method):
    normalize = lambda s: re.sub(r"\s+", "", s)
    return (method["name"], tuple(normalize(t) for t, _ in method["params"]), method["const"])


def parse_interface(name, sources, seen=None):
    seen = set() if seen is None else seen
    if name in seen:
        raise ValueError("cyclic interface inheritance")
    bases, body = sources[name]
    inherited = []
    for base in split_params(bases):
        base = re.sub(r"\b(public|protected|private|virtual)\b", "", base).strip()
        if base:
            if base not in sources:
                raise ValueError("unknown interface base " + base)
            inherited += parse_interface(base, sources, seen | {name})
    methods = []
    pattern = r"\bvirtual\s+([^;{}()]*?)(~?\w+)\s*\(([^()]*)\)\s*(const\b)?"
    for match in re.finditer(pattern, body, re.S):
        prefix, method, params, const = match.groups()
        convention = ("stdcall" if re.search(r"\b(STDMETHODCALLTYPE|__stdcall|WINAPI)\b", prefix) else
                      "cdecl" if "TJS_INTF_METHOD" in prefix or "__cdecl" in prefix else "thiscall")
        result = re.sub(r"\b(TJS_INTF_METHOD|__cdecl|__thiscall|STDMETHODCALLTYPE|__stdcall|WINAPI)\b", "", prefix).strip()
        destructor = method.startswith("~")
        arguments = []
        for i, param in enumerate(split_params(params)):
            param = param.split("=", 1)[0].strip()
            declaration = re.fullmatch(r"(.+?[\s*&])([A-Za-z_]\w*)", param)
            if not declaration:
                raise ValueError("unsupported interface argument " + param)
            arguments.append((declaration[1].strip(), declaration[2]))
        methods.append(dict(name="~" if destructor else method, result="void*" if destructor else result,
                            params=[("uint32_t", "flags")] if destructor else arguments,
                            convention=convention, const=bool(const), destructor=destructor,
                            pure=bool(re.match(r"\s*=\s*0\b", body[match.end():]))))
    if len(methods) != len(re.findall(r"\bvirtual\b", body)):
        raise ValueError("unsupported virtual declaration in " + name)
    groups = {}
    for method in methods:
        groups.setdefault(method["name"], []).append(method)
    slots = inherited[:]
    for overloads in groups.values():
        for method in reversed(overloads):
            old = next((i for i, slot in enumerate(slots) if method_key(slot) == method_key(method)), None)
            if old is None:
                slots.append(method)
            else:
                slots[old] = method
    return slots


def interface_table(sdk, core_header, include_dirs, export_types=()):
    guest = class_sources(active_text(Path(sdk).read_text(errors="replace")))
    for name, declaration in class_sources(active_text(Path(core_header).read_text(errors="replace"))).items():
        guest.setdefault(name, declaration)
    engine = {}
    for directory in include_dirs:
        for path in sorted(Path(directory).rglob("*.h")):
            engine.update(class_sources(active_text(path.read_text(errors="replace"))))
    for name in ("IUnknown", "ISequentialStream", "IStream"):
        if name in engine:
            guest.setdefault(name, engine[name])
    callbacks = callback_declarations(active_text(Path(sdk).read_text(errors="replace")))
    names, rows, visited_callbacks = [], [], set()
    def reachable(name):
        if name in callbacks and name not in visited_callbacks:
            visited_callbacks.add(name)
            for dependency in re.findall(r"\b\w+\b", " ".join(callbacks[name])):
                reachable(dependency)
        if name not in guest:
            return
        slots = parse_interface(name, guest)
        if not slots:
            return
        bases, body = guest[name]
        if re.search(r"\bvirtual\b", body) and any(method["pure"] for method in slots):
            if name not in names:
                names.append(name)
                for derived in DISCRIMINATED_INTERFACES.get(name, ()):
                    reachable(derived)
        else:
            for base in split_params(bases):
                reachable(re.sub(r"\b(public|protected|private|virtual)\b", "", base).strip())
    for identifier in re.findall(r"\b\w+\b", " ".join(export_types)):
        reachable(identifier)
    for name in names:
        if name not in guest:
            raise ValueError("SDK interface declaration missing: " + name)
        slots = parse_interface(name, guest)
        for method in slots:
            for identifier in re.findall(r"\b\w+\b", " ".join([method["result"]] + [t for t, _ in method["params"]])):
                reachable(identifier)
        native = parse_interface(name, engine) if name in engine else None
        if native is None:
            raise ValueError("engine interface declaration missing: " + name)
        keys = {method_key(m): m for m in native}
        for method in slots:
            method["supported"] = method_key(method) in keys
            if method["supported"]:
                counterpart = keys[method_key(method)]
                if (re.sub(r"\s+", "", counterpart["result"]) != re.sub(r"\s+", "", method["result"])
                        or counterpart["convention"] != method["convention"]):
                    raise ValueError("interface signature divergence: " + name + "::" + method["name"])
        facade = ({method_key(m) for m in slots if not m["destructor"]} !=
                  {method_key(m) for m in native if not m["destructor"]})
        rows.append(dict(name=name, slots=slots, native=native, facade=facade))
    return rows


def callback_declarations(text):
    return {name: (result.strip(), params) for result, name, params in re.findall(
        r"typedef\s+([^;{}]+?)\(\s*(?:\w+\s*)?\*\s*(\w+)\s*\)\s*\(([^;{}]*)\)\s*;", text, re.S)}


def callback_types(params):
    result = []
    for param in split_params(params):
        param = re.sub(r"\b(class|struct)\s+", "", param.strip())
        declaration = re.fullmatch(r"(.+?[\s*&])([A-Za-z_]\w*)", param)
        result.append(declaration[1].strip() if declaration else param)
    return result


def generate_callbacks(sdk, include_dirs, export_types):
    guest = callback_declarations(active_text(Path(sdk).read_text(errors="replace")))
    native = {}
    for directory in include_dirs:
        for header in sorted(Path(directory).rglob("*.h")):
            native.update(callback_declarations(active_text(header.read_text(errors="replace"))))
    used = set(re.findall(r"\b\w+\b", " ".join(export_types)))
    lines = []
    normalize = lambda s: re.sub(r"\s+", "", s)
    for name in sorted(used & native.keys()):
        reason = "callback declaration absent from SDK"
        if name in guest:
            result, params = guest[name]
            native_result, native_params = native[name]
            types, native_types = callback_types(params), callback_types(native_params)
            if (normalize(result) == normalize(native_result) and len(types) <= len(native_types)
                    and list(map(normalize, types)) == list(map(normalize, native_types[:len(types)]))):
                words = " + ".join("slots<" + t + ">" for t in types) or "0"
                lines += ["#ifdef XPK_CALLBACK", f'XPK_CALLBACK("{name}", {name}, ({words}))', "#endif"]
                continue
            reason = "callback signature divergence"
        lines += ["#ifdef XPK_CALLBACK_MISSING", f'XPK_CALLBACK_MISSING("{name}", "{reason}")', "#endif"]
    return "\n".join(lines) + "\n"


def generate_interfaces(rows):
    lines = ["// Generated SDK MSVC slots and engine adapters; do not edit.", "#ifdef XPK_INTERFACE_DECLS"]
    native_name = lambda name: name
    for i, row in enumerate(rows):
        lines.append(f'template<> struct interface_type<{native_name(row["name"])}> {{ static constexpr int id = {i}; static constexpr const char* name = "{row["name"]} *"; }};')
    lines.append("#elif defined(XPK_INTERFACE_BASES)")
    for row in rows:
        lines.append(f'XPK_INTERFACE_BASE({native_name(row["name"])})')
    lines.append("#elif defined(XPK_INTERFACE_PROXIES)")
    for row in rows:
        name, slots, native = native_name(row["name"]), row["slots"], row["native"]
        lines += [f"template<> struct proxy<{name}> : {name}, proxy_state {{",
                  f"explicit proxy(uint32_t guest) : proxy_state(guest, interface_type<{name}>::id, static_cast<{name}*>(this), dispose) {{}}",
                  "static void dispose(proxy_state* state) { delete static_cast<proxy*>(state); }"]
        destructor = next((i for i, m in enumerate(slots) if m["destructor"]), -1)
        lines.append(f"~proxy() noexcept {{ proxy_destruct(this, {destructor}); }}")
        for method in native:
            if method["destructor"]:
                continue
            params = ", ".join(t + " " + n for t, n in method["params"])
            arguments = ", ".join(n for _, n in method["params"])
            qualifiers = " const" if method["const"] else ""
            lines.append(f'{method["result"]} {method["name"]}({params}){qualifiers} override {{')
            slot = next((i for i, m in enumerate(slots) if method_key(m) == method_key(method)), None)
            if slot is None:
                lines.append(f'throw std::runtime_error("xpk: engine API divergence: {row["name"]}::{method["name"]}");')
            else:
                types = ", ".join(t for t, _ in method["params"])
                template_args = method["result"] + (", " + types if types else "")
                suffix = ", " + arguments if arguments else ""
                call = f'proxy_call<{template_args}>(this, {slot}, {str(method["convention"] == "thiscall").lower()}{suffix})'
                if name == "IStream" and method["name"] == "Stat":
                    call = f'proxy_stat(this, {slot}{suffix})'
                if method["name"] in ("Release", "Destruct", "AddRef"):
                    if method["result"] == "void":
                        lines.append(call + ";")
                        lines.append(f'proxy_lifetime(this, {str(method["name"] == "AddRef").lower()}, {str(method["name"] == "Destruct").lower()}, 0, true);')
                    else:
                        lines.append("auto result = " + call + ";")
                        local = str(method["result"] == "tjs_error").lower()
                        lines.append(f'proxy_lifetime(this, {str(method["name"] == "AddRef").lower()}, {str(method["name"] == "Destruct").lower()}, result, {local}); return result;')
                else:
                    lines.append("return " + call + ";")
            lines.append("}")
        lines.append("};")
    lines.append("#elif defined(XPK_INTERFACE_REGISTRY)")
    for row in rows:
        name = native_name(row["name"])
        lines.append(f'XPK_INTERFACE_ENTRY("{row["name"]}", {name})')
    lines.append("#elif defined(XPK_INTERFACE_METHODS)")
    widths = ["size_t(" + (" + ".join("slots<" + t + ">" for t, _ in m["params"]) or "0") + ")"
              for row in rows for m in row["slots"]]
    lines.append("constexpr size_t native_frame_words = std::max({size_t(0), " + ", ".join(widths) + "});")
    for row in rows:
        name = native_name(row["name"])
        for slot, method in enumerate(row["slots"]):
            params = ", ".join(t + " " + n for t, n in method["params"])
            arguments = ", ".join(n for _, n in method["params"])
            lines.append(f'{method["result"]} method_{row["name"]}_{slot}({name}* self' + (", " + params if params else "") + ") {")
            if not method["supported"]:
                lines.append(f'throw std::runtime_error("xpk: engine API divergence: {row["name"]}::{method["name"]}");')
            elif method["destructor"]:
                lines.append("if (flags & 1) delete self; else self->~" + name + "(); return self;")
            elif name == "IStream" and method["name"] == "Stat":
                lines.append(f'return native_stat(self, {arguments});')
            else:
                lines.append(f'return self->{method["name"]}({arguments});')
            lines.append("}")
        lines.append(f'const virtual_slot slots_{row["name"]}[] = {{')
        for slot, method in enumerate(row["slots"]):
            types = " + ".join("slots<" + t + ">" for t, _ in method["params"]) or "0"
            lifetime = ("destroy" if method["destructor"] or method["name"] == "Destruct" else
                        "release" if method["name"] == "Release" and method["result"] not in ("void", "tjs_error") else "none")
            lines.append(f'{{&thunk<decltype(&method_{row["name"]}_{slot})>::invoke, reinterpret_cast<void*>(&method_{row["name"]}_{slot}), convention::{method["convention"]}, {types}, native_lifetime::{lifetime}}},')
        lines.append("};")
    lines.append("const interface_descriptor interface_descriptors[] = {")
    for row in rows:
        name = native_name(row["name"])
        native_count = len(row["native"]) + sum(m["destructor"] for m in row["native"])
        lines.append(f'{{&typeid({name}), slots_{row["name"]}, {len(row["slots"])}, {native_count}}},')
    lines += ["};", "#endif"]
    return "\n".join(lines) + "\n"


def split_params(text):
    parts, start, depth = [], 0, 0
    for i, char in enumerate(text):
        if char in "(<[{":
            depth += 1
        elif char in ")>]}":
            depth -= 1
        elif char == "," and depth == 0:
            parts.append(text[start:i].strip())
            start = i + 1
    if depth:
        raise ValueError("unbalanced parameter list")
    parts.append(text[start:].strip())
    return parts if text.strip() not in ("", "void") else []


def extract(source, include_dirs):
    packed = re.search(r"compressed_functable\[\]\s*=\s*\{(.*?)\}", source, re.S)
    order = re.search(r"func_ptrs\[\]\s*=\s*\{(.*?)\}", source, re.S)
    if not packed or not order:
        raise ValueError("missing compressed_functable or func_ptrs")
    data = bytes(int(n, 0) for n in re.findall(r"0x[\da-fA-F]+|\d+", packed[1]))
    decoded = zlib.decompress(data)
    if decoded and not decoded.endswith(b"\0"):
        raise ValueError("unterminated signature table")
    signatures = decoded[:-1].decode("utf-8").split("\0") if decoded else []
    names = re.findall(r"TVP_Stub_[\da-f]+", order[1])
    prototypes = {}
    for result, name, params in re.findall(
            r"^static\s+(.*?)\s+__stdcall\s+(TVP_Stub_[\da-f]+)\((.*?)\)\s*\{",
            source, re.M | re.S):
        types = []
        for param in split_params(params):
            param = param.split("=", 1)[0].strip()
            match = re.fullmatch(r"(.+?[\s*&])([A-Za-z_]\w*)", param)
            if not match:
                raise ValueError("unsupported parameter declaration: " + param)
            types.append(match[1].strip())
        if name in prototypes:
            raise ValueError("duplicate stub " + name)
        prototypes[name] = (result.strip(), types)
    count = re.search(r"function_count\s*=\s*(\d+)", source)
    if len(names) != len(signatures) or (count and len(names) != int(count[1])):
        raise ValueError("signature/pointer count mismatch")
    if len(set(signatures)) != len(signatures) or len(set(names)) != len(names):
        raise ValueError("duplicate signature or ordered stub")
    identifiers = set("void bool char wchar_t char16_t char32_t short int long signed unsigned float double const volatile size_t".split())
    for directory in include_dirs:
        directory = Path(directory)
        if not directory.is_dir():
            raise ValueError("include directory does not exist: " + str(directory))
        for header in directory.rglob("*"):
            if header.suffix in (".h", ".hpp"):
                text = header.read_text(errors="replace")
                text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
                identifiers.update(re.findall(r"\b[A-Za-z_]\w*\b", text))
    entries = []
    for signature, name in zip(signatures, names):
        if name != "TVP_Stub_" + hashlib.md5(signature.encode()).hexdigest():
            raise ValueError("signature/stub hash mismatch: " + signature)
        result, types = prototypes[name]
        missing = sorted(set(re.findall(r"\b[A-Za-z_]\w*\b", " ".join([result] + types))) - identifiers)
        entries.append((signature, result, types, missing if include_dirs else []))
    return entries


def generate(source, include_dirs):
    lines = ["// Generated from FuncStubs.cpp by xpk_generate.py; do not edit."]
    for signature, result, types, missing in extract(source, include_dirs):
        args = ", ".join(types)
        if missing:
            lines.append(f"XPK_REJECTED({json.dumps(signature)}, {result}, ({args}), "
                         f'"type absent from engine headers", {json.dumps(", ".join(missing))})')
        else:
            lines.append(f"XPK_EXPORT({json.dumps(signature)}, {result}, ({args}))")
    return "\n".join(lines) + "\n"


def stub_bodies(source, signatures):
    entries = {row[0] for row in extract(source, [])}
    result = []
    for signature in signatures:
        if signature not in entries:
            raise ValueError("unknown stub signature: " + signature)
        name = "TVP_Stub_" + hashlib.md5(signature.encode()).hexdigest()
        match = re.search(r"^static\s+[^{}]*?\b" + name + r"\([^{}]*?\)\s*\{", source, re.M)
        depth, end = 1, match.end()
        while depth and end < len(source):
            depth += (source[end] == "{") - (source[end] == "}")
            end += 1
        if depth:
            raise ValueError("unterminated stub body: " + signature)
        result.append(source[match.start():end])
    return "\n".join(result) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--include-dir", action="append", default=[])
    parser.add_argument("--sdk-header", type=Path)
    parser.add_argument("--sdk-core-header", type=Path)
    parser.add_argument("--interfaces-output", type=Path)
    parser.add_argument("--interface-json", type=Path)
    parser.add_argument("--stub-body", action="append", help="Emit selected signature's verbatim stub definition instead of metadata")
    args = parser.parse_args()
    try:
        source = args.source.read_text()
        output = stub_bodies(source, args.stub_body) if args.stub_body else generate(source, args.include_dir)
        args.output.write_text(output)
        if args.sdk_header:
            core = args.sdk_core_header or args.sdk_header.parents[2] / "core/tjs2/tjs.h"
            export_types = [t for _, result, params, missing in extract(source, args.include_dir)
                            if not missing for t in [result] + params]
            rows = interface_table(args.sdk_header, core, args.include_dir, export_types)
            if not args.interfaces_output:
                raise ValueError("--sdk-header requires --interfaces-output")
            args.interfaces_output.write_text(generate_interfaces(rows))
            export_types += [t for row in rows for method in row["slots"]
                             for t in [method["result"]] + [t for t, _ in method["params"]]]
            args.interfaces_output.with_name("xpk_callbacks.inc").write_text(
                generate_callbacks(args.sdk_header, args.include_dir, export_types))
            if args.interface_json:
                args.interface_json.write_text(json.dumps(rows, indent=2) + "\n")
    except (ValueError, OSError, zlib.error) as error:
        parser.exit(1, f"xpk_generate: {error}\n")


if __name__ == "__main__":
    main()
