#!/usr/bin/env python3
"""Build-only fixtures for the pinned SDK/engine integration test."""
import hashlib
import importlib.util
from pathlib import Path
import re
import subprocess
import sys

sys.dont_write_bytecode = True


ROOT = Path(__file__).resolve().parents[1]


def fixtures(stubs, core, output):
    spec = importlib.util.spec_from_file_location("xpk_generate", ROOT / "tools/xpk_generate.py")
    generator = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(generator)
    source = Path(stubs).read_text()
    names = {"TJSCreateNativeClassForPlugin", "TJSCreateNativeClassMethod", "TJSCreateNativeClassConstructor",
             "TJSCreateNativeClassProperty", "TJSNativeClassRegisterNCM", "TJSNativeClassSetClassID",
             "TJSRegisterNativeClass", "TJSAllocVariantOctet", "TJSDeallocVariantOctet",
             "TVPGetScriptDispatch", "TVPAddLog", "TVPThrowExceptionMessage",
             "TVPCreateBinaryStreamAdapter", "TVPRegisterStorageMedia", "TVPUnregisterStorageMedia",
             "TVPThrowPluginUnboundFunctionError"}
    signatures = []
    for signature, *_ in generator.extract(source, []):
        free = re.search(r" ::(\w+)\(", signature)
        if re.search(r"\btTJS(?:Variant|String|VariantString|VariantOctet)::", signature) or (free and free[1] in names):
            if free and free[1] in {"TVPThrowExceptionMessage", "TVPThrowPluginUnboundFunctionError", "TJSAllocVariantOctet"}:
                if signature not in {"void ::TVPThrowExceptionMessage(const tjs_char *)",
                                     "void ::TVPThrowPluginUnboundFunctionError(const char *)",
                                     "tTJSVariantOctet * ::TJSAllocVariantOctet(const tjs_uint8 *,tjs_uint)"}:
                    continue
            signatures.append(signature)
    output = Path(output)
    attribution = "// Generated verbatim from pinned engine FuncStubs.cpp; copyright W.Dee and contributors.\n"
    (output / "xpk_host_stubs.inc").write_text(attribution + generator.stub_bodies(source, signatures))
    (output / "xpk_host_exports.inc").write_text("".join(
        f'    xpk_add_export({signature!r}, reinterpret_cast<void*>(&TVP_Stub_{hashlib.md5(signature.encode()).hexdigest()}));\n'.replace("'", '"')
        for signature in signatures))
    body = generator.class_sources(Path(core).read_text())["tTJSBinaryStream"][1]
    (output / "xpk_guest_stream.inc").write_text(
        "// Extracted from pinned krkr2 SDK tjs.h; copyright W.Dee and contributors.\n"
        + "class tTJSBinaryStream {" + body + "};\n")
    types = [t for _, result, params, _ in generator.extract(source, []) for t in [result] + params]
    rows = generator.interface_table(Path(core).parents[2] / "plugins/win32/tp_stub.h", core,
                                     [Path(stubs).parents[2]], types)
    declarations = generator.class_sources((ROOT / "test/xpk_native.h").read_text())
    for name in declarations:
        methods = generator.parse_interface(name, declarations)
        for method in methods:
            method["supported"] = True
        rows.append(dict(name=name, slots=methods, native=methods))
    (output / "xpk_native_interfaces.inc").write_text(generator.generate_interfaces(rows))


def plugin(clang, linker, sdk, output):
    output = Path(output)
    flags = [clang, "--target=i686-pc-windows-msvc", "-fgnuc-version=4.2.1", "-D__i386__", "-D_X86_",
             "-msse2", "-std=c++17", "-O2", "-g", "-fno-rtti", "-fno-stack-protector", "-fno-builtin",
             "-ffunction-sections", "-fdata-sections", "-isystem", "/usr/share/mingw-w64/include",
             "-I" + sdk, "-I" + str(output)]
    subprocess.run(flags + ["-fno-exceptions", "-c", str(ROOT / "test/xpk_plugin.cpp"), "-o", str(output / "xpk_plugin.obj")], check=True)
    sdk_args = ["-fno-delete-null-pointer-checks", "-c", str(Path(sdk) / "tp_stub.cpp"), "-o", str(output / "xpk_sdk.obj")]
    subprocess.run(flags + ["-fexceptions", "-fcxx-exceptions"] + sdk_args, check=True)
    link = [linker, "/dll", "/noentry", "/nodefaultlib", "/safeseh:no", "/opt:ref", "/opt:noicf",
            "/export:V2Link=_V2Link@4", "/export:V2Unlink=_V2Unlink@0", "/out:" + str(output / "xpk_plugin.dll"),
            str(output / "xpk_plugin.obj"), str(output / "xpk_sdk.obj"), "/usr/i686-w64-mingw32/lib/libkernel32.a"]
    result = subprocess.run(link, capture_output=True, text=True)
    if result.returncode:
        print(result.stdout + result.stderr, flush=True)
        if not re.search(r"__CxxFrameHandler|_CxxThrowException", result.stderr):
            result.check_returncode()
        shim = output / "xpk_no_throw.h"
        shim.write_text("[[noreturn]] inline void XpkUnhandledSDKException() { __builtin_trap(); }\n#define throw XpkUnhandledSDKException(); (void)\n")
        subprocess.run(flags + ["-fno-exceptions", "-include", str(shim)] + sdk_args, check=True)
        subprocess.run(link, check=True)
        print("SDK exceptions: MSVC EH requires CRT; using documented -include throw/trap shim", flush=True)
    else:
        print("SDK exceptions: unchanged tp_stub.cpp compiled with real exceptions, linked without CRT", flush=True)


if __name__ == "__main__":
    {"fixtures": fixtures, "plugin": plugin}[sys.argv[1]](*sys.argv[2:])
