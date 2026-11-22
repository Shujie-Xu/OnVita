import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import zlib

spec = importlib.util.spec_from_file_location("generator", Path(__file__).parents[1] / "tools/xpk_generate.py")
generator = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(generator)


def fixture(rows):
    names = ["TVP_Stub_" + hashlib.md5(sig.encode()).hexdigest() for sig, _, _ in rows]
    data = zlib.compress(b"".join(sig.encode() + b"\0" for sig, _, _ in rows))
    declarations = "\n".join(f"static {ret} __stdcall {name}({args}) {{}}"
                             for name, (_, ret, args) in zip(names, rows))
    return (declarations + "\nstatic unsigned char compressed_functable[] = {" +
            ",".join(hex(n) for n in data) + "};\nstatic void* func_ptrs[] = {" +
            ",".join(names) + "};\nconst int function_count = " + str(len(rows)) + ";")


class GenerateTests(unittest.TestCase):
    def test_engine_loader_link_status(self):
        source = (Path(__file__).resolve().parents[2] / "krkr/src/engine/x86/x86_plugin.cpp").read_text()
        start = source.index("bool load_x86_plugin(")
        loader = source[start:source.index("\n}\n", start) + 3]
        program = """#include <cstdint>
            #include <cstring>
            #include <memory>
            #include <utility>
            #include <vector>
            struct ttstr { bool IsEmpty() const { return false; } };
            struct tTJSBinaryStream {
                unsigned GetSize() { return 4; }
                void ReadBuffer(void* data, unsigned size) { std::memset(data, 0, size); }
            };
            struct xp_module { uint8_t* base = nullptr; uint32_t entry = 0; };
            struct engine_error {};
            int32_t status;
            bool has_link = true, abort_link = false, complete = true;
            unsigned links = 0;
            ttstr plugin_path(const ttstr&) { return {}; }
            constexpr unsigned TJS_BS_READ = 0;
            tTJSBinaryStream* TVPCreateStream(const ttstr&, unsigned) { return new tTJSBinaryStream; }
            void xp_init() {} void xpk_init() {} void TVPExportFunctions() {}
            void require(int ok) { if (!ok) throw engine_error{}; }
            int xp_win32(const char*, const char*) { return 0; }
            int xp_load(xp_module*, const uint8_t*, unsigned, int, decltype(&xp_win32)) { return 1; }
            int xp_call(uint32_t, uint32_t* result, int, ...) { *result = 1; return complete; }
            uint32_t xp_export(const xp_module*, const char*) { return has_link; }
            int32_t xpk_link(const xp_module*) { ++links; if (abort_link) throw engine_error{}; return status; }
            """ + loader + """
            int main() {
                for (int32_t value : {0, 1, INT32_MAX, INT32_MIN, int32_t(0x80004005u)}) {
                    status = value;
                    if (load_x86_plugin({}) != (value >= 0)) return 1;
                }
                has_link = false;
                auto before = links;
                if (!load_x86_plugin({}) || links != before) return 2;
                has_link = true; abort_link = true;
                try { load_x86_plugin({}); return 3; } catch (const engine_error&) {}
                abort_link = false; complete = false;
                try { load_x86_plugin({}); return 4; } catch (const engine_error&) {}
                complete = true; status = 0;
                if (!load_x86_plugin({})) return 5;
            }
            """
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "loader.cpp"
            source.write_text(program)
            subprocess.run(["c++", "-std=c++17", "-O2", "-g", str(source), "-o", str(root / "loader")], check=True)
            subprocess.run([str(root / "loader")], check=True)

    def test_stdcall_spellings(self):
        sources = generator.class_sources("""class COM {
            virtual int STDMETHODCALLTYPE One(int x) = 0;
            virtual int __stdcall Two(int x) = 0;
            virtual int WINAPI Three(int x) = 0;
        };""")
        methods = generator.parse_interface("COM", sources)
        self.assertEqual([m["result"] for m in methods], ["int"] * 3)
        self.assertEqual([m["convention"] for m in methods], ["stdcall"] * 3)

    def test_native_adapters_ignore_host_slot_layout(self):
        sdk_text = """class Base { public: virtual ~Base() {}
            virtual int Over(int value) = 0; virtual int Over(float value) = 0;
            virtual int Tail() = 0; };"""
        native_text = """class Base { public: virtual ~Base() {}
            virtual int Over(int value) { return value + 100; }
            virtual int Extra() { return 900; }
            virtual int Over(float value) { return int(value) + 200; }
            virtual int Tail() { return 300; } };"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk, core = root / "sdk.h", root / "core.h"
            sdk.write_text(sdk_text)
            core.write_text(native_text)
            rows = generator.interface_table(sdk, core, [root], ["Base *"])
            generated = generator.generate_interfaces(rows)
            program = """#include <algorithm>
                #include <cstddef>
                #include <cstdint>
                #include <stdexcept>
                #include <typeinfo>
                template<class T> constexpr size_t slots = (sizeof(T) + 3) / 4;
                template<class T> struct thunk { static uint64_t invoke(uint32_t*, void*) { return 0; } };
                enum class convention { cdecl, stdcall, thiscall };
                enum class native_lifetime { none, destroy, release };
                struct virtual_slot { uint64_t (*invoke)(uint32_t*, void*); void* function; convention abi; size_t words; native_lifetime lifetime; };
                struct interface_descriptor { const std::type_info* type; const virtual_slot* slots; size_t count, native_count; };
                """ + native_text + "\n#define XPK_INTERFACE_METHODS\n" + generated + """
                int main() {
                    Base object;
                    auto table = *reinterpret_cast<void***>(&object);
                    if (reinterpret_cast<int(*)(Base*)>(table[3])(&object) != 900) return 1;
                    if (method_Base_1(&object, 7.0f) != 207) return 2;
                    if (method_Base_2(&object, 7) != 107) return 3;
                    if (method_Base_3(&object) != 300) return 4;
                }
                """
            source = root / "adapter.cpp"
            source.write_text(program)
            subprocess.run(["c++", "-std=c++17", "-O2", "-g", str(source), "-o", str(root / "adapter")], check=True)
            subprocess.run([str(root / "adapter")], check=True)

    def test_transitive_interfaces_and_callbacks(self):
        declarations = """
            typedef iLeaf * (*MakeLeaf)();
            class iRoot { virtual void TJS_INTF_METHOD Set(MakeLeaf make) = 0; };
            class iLeaf { virtual iEnd * TJS_INTF_METHOD Get() = 0; };
            class iEnd { virtual void TJS_INTF_METHOD Done() = 0; };
            class Concrete : public iRoot {};
        """
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk, core = root / "sdk.h", root / "tjs.h"
            sdk.write_text(declarations)
            core.write_text("")
            rows = generator.interface_table(sdk, core, [root], ["Concrete *"])
            self.assertEqual([r["name"] for r in rows], ["iRoot", "iLeaf", "iEnd"])
            self.assertIn('XPK_CALLBACK("MakeLeaf", MakeLeaf, (0))',
                          generator.generate_callbacks(sdk, [root], ["MakeLeaf"]))

    def test_discriminated_handler_interfaces(self):
        declarations = """
            class iProvider { virtual iTVPBaseTransHandler * Get() = 0; };
            class iTVPBaseTransHandler { virtual void Release() = 0; };
            class iTVPDivisibleTransHandler : public iTVPBaseTransHandler {
                virtual void StartProcess() = 0; };
            class iTVPGiveUpdateTransHandler : public iTVPBaseTransHandler {
                virtual void Process(iUpdater * updater) = 0; };
            class iUpdater { virtual void Update() = 0; };
        """
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk, core = root / "sdk.h", root / "tjs.h"
            sdk.write_text(declarations)
            core.write_text("")
            self.assertEqual(generator.interface_table(sdk, core, [root]), [])
            rows = generator.interface_table(sdk, core, [root], ["iProvider *"])
            self.assertEqual([r["name"] for r in rows], ["iProvider", "iTVPBaseTransHandler",
                "iTVPDivisibleTransHandler", "iTVPGiveUpdateTransHandler", "iUpdater"])
            generated = generator.generate_interfaces(rows)
            self.assertIn("proxy<iTVPDivisibleTransHandler>", generated)
            self.assertIn("proxy<iTVPGiveUpdateTransHandler>", generated)

    def test_callback_conventions_and_divergence(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk = root / "sdk.h"
            sdk.write_text("typedef void (CALL_CONVENTION *Filter)(void *info); typedef int (*Bad)(float x);")
            engine = root / "engine"
            engine.mkdir()
            (engine / "native.h").write_text("typedef void (*Filter)(void *info, void *context);"
                "typedef int (*Bad)(int x); typedef void (*Missing)();")
            generated = generator.generate_callbacks(sdk, [engine], ["Filter", "Bad", "Missing"])
            self.assertIn('XPK_CALLBACK("Filter", Filter, (slots<void *>))', generated)
            self.assertIn('XPK_CALLBACK_MISSING("Bad", "callback signature divergence")', generated)
            self.assertIn('XPK_CALLBACK_MISSING("Missing", "callback declaration absent from SDK")', generated)

    def test_interface_empty_and_errors(self):
        self.assertEqual(generator.parse_interface("Empty", {"Empty": ("", "")}), [])
        with self.assertRaisesRegex(ValueError, "unterminated class"):
            generator.class_sources("class Broken { virtual void f();")
        with self.assertRaisesRegex(ValueError, "cyclic"):
            generator.parse_interface("Loop", {"Loop": ("public Loop", "")})
        with self.assertRaisesRegex(ValueError, "argument"):
            generator.parse_interface("Bad", {"Bad": ("", "virtual void f(int) = 0;")})

    def test_sdk_slots_against_clang_msvc(self):
        sdk = Path(os.environ.get("XPK_SDK_HEADER", str(Path.home() /
            "krkr2/kirikiri2/branches/2.32stable/kirikiri2/src/plugins/win32/tp_stub.h")))
        core = sdk.parents[2] / "core/tjs2/tjs.h"
        engine = Path(os.environ.get("XPK_ENGINE_SOURCE", str(Path.home() / "Kirikiroid2Yuri/src/core")))
        source = (engine / "base/win32/FuncStubs.cpp").read_text()
        types = [t for _, result, params, _ in generator.extract(source, []) for t in [result] + params]
        rows = generator.interface_table(sdk, core, [engine], types)
        self.assertEqual(len(rows), 17)
        com = next(row for row in rows if row["name"] == "IStream")
        self.assertEqual(len(com["slots"]), 14)
        self.assertEqual({m["convention"] for m in com["slots"]}, {"stdcall"})
        generated = generator.generate_interfaces(rows)
        self.assertIn("proxy_stat(this, 12, pstatstg, grfStatFlag)", generated)
        self.assertIn("native_stat(self, pstatstg, grfStatFlag)", generated)
        self.assertIn("tTVPContinuousEventCallbackIntf", {r["name"] for r in rows})
        self.assertTrue({"iTVPDivisibleTransHandler", "iTVPGiveUpdateTransHandler"}
                        <= {r["name"] for r in rows})
        self.assertEqual([r["name"] for r in rows if r["facade"]], ["iTVPScanLineProvider"])
        stream = generator.class_sources(generator.active_text(core.read_text(errors="replace")))["tTJSBinaryStream"]
        program = ['#include <windows.h>', '#include <objidl.h>', '#undef LoadImage', f'#include "{sdk}"',
                   "class tTJSBinaryStream {" + stream[1] + "};"]
        fixtures = generator.class_sources("""
            class Base { public: virtual int __cdecl a(int value) = 0;
                virtual ~Base() {} virtual int over(int value) = 0;
                virtual int middle() = 0; virtual int over(float value) = 0; };
            class Child : public Base { public: virtual int over(int value) = 0;
                virtual int tail(int value) = 0; virtual int tail(float value) = 0; };
        """)
        program.append("class Base { public: " + fixtures["Base"][1] + "};")
        program.append("class Child : public Base { public: " + fixtures["Child"][1] + "};")
        rows += [dict(name="Child", slots=generator.parse_interface("Child", fixtures))]
        for row in rows:
            name = row["name"]
            program.append(f"struct Probe_{name} : {name} {{")
            for method in row["slots"]:
                if method["destructor"]:
                    program.append(f"~Probe_{name}() override {{}}")
                else:
                    params = ", ".join(t + " " + n for t, n in method["params"])
                    convention = {"cdecl": "__cdecl ", "stdcall": "__stdcall ", "thiscall": ""}[method["convention"]]
                    const = " const" if method["const"] else ""
                    body = "" if method["result"] == "void" else "return {};"
                    program.append(f'{method["result"]} {convention}{method["name"]}({params}){const} override {{{body}}}')
            program.append(f"}} probe_{name};")
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory, "slots.cpp")
            source.write_text("\n".join(program))
            result = subprocess.run(["clang++", "--target=i686-pc-windows-msvc", "-fgnuc-version=4.2.1",
                "-D__i386__", "-D_X86_", "-msse2", "-std=c++17", "-fno-rtti", "-fno-exceptions",
                "-isystem", "/usr/share/mingw-w64/include", "-Xclang", "-fdump-vtable-layouts",
                "-c", str(source), "-o", str(Path(directory, "slots.obj"))], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
        for row in rows:
            name = row["name"]
            dump = re.search(r"VFTable for [^\n]* in 'Probe_" + name + r"' \(\d+ entr(?:y|ies)\)\.\n(.*?)(?:\n\n|$)", result.stdout, re.S)
            self.assertIsNotNone(dump, result.stdout)
            actual = re.findall(r"\d+ \| .*?::(~?\w+)\(([^)]*)\)", dump[1])
            self.assertEqual(["~" if n.startswith("~") else n for n, _ in actual], [m["name"] for m in row["slots"]])
            if name == "Child":
                self.assertEqual([(n, a) for n, a in actual if n in ("over", "tail")],
                                 [("over", "float"), ("over", "int"), ("tail", "float"), ("tail", "int")])

    def test_generic_facade_and_signature_divergence(self):
        declarations = "\n".join("class " + name + " { virtual void TJS_INTF_METHOD Invoke() = 0; };"
                                 for name in ("iTJSDispatch2", "iTJSNativeInstance"))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sdk, core = root / "sdk.h", root / "tjs.h"
            sdk.write_text(declarations)
            core.write_text("")
            engine = root / "engine"
            engine.mkdir()
            native = engine / "native.h"
            native.write_text(declarations.replace("class iTJSNativeInstance { virtual void TJS_INTF_METHOD Invoke",
                                                  "class iTJSNativeInstance { virtual void TJS_INTF_METHOD Other"))
            rows = generator.interface_table(sdk, core, [engine], ["iTJSDispatch2 *", "iTJSNativeInstance *"])
            self.assertEqual([r["name"] for r in rows if r["facade"]], ["iTJSNativeInstance"])
            self.assertIn("engine API divergence: iTJSNativeInstance::Invoke", generator.generate_interfaces(rows))
            native.write_text(declarations.replace("virtual void", "virtual int", 1))
            with self.assertRaisesRegex(ValueError, "signature divergence"):
                generator.interface_table(sdk, core, [engine], ["iTJSDispatch2 *"])

    def test_exact_types_order_and_defaults(self):
        source = fixture([("one", "const Item &", "const Item & value, unsigned long count = 0"),
                          ("two", "void", "")])
        output = generator.generate(source, [])
        self.assertIn('XPK_EXPORT("one", const Item &, (const Item &, unsigned long))', output)
        self.assertIn('XPK_EXPORT("two", void, ())', output)
        self.assertLess(output.index('"one"'), output.index('"two"'))

    def test_empty(self):
        self.assertEqual(generator.extract(fixture([]), []), [])

    def test_stub_bodies(self):
        source = fixture([("one", "int", "int value"), ("two", "void", "")])
        expected = source.splitlines()[1]
        self.assertEqual(generator.stub_bodies(source, ["two"]), expected + "\n")
        with self.assertRaisesRegex(ValueError, "unknown stub"):
            generator.stub_bodies(source, ["missing"])

    def test_generic_missing_type(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "types.h").write_text("struct Present {}; // NotDeclared\n")
            output = generator.generate(fixture([("known", "void", "Present * value"),
                                                  ("missing", "void", "NotDeclared value")]), [directory])
        self.assertIn('XPK_EXPORT("known", void, (Present *))', output)
        self.assertIn('XPK_REJECTED("missing", void, (NotDeclared), "type absent from engine headers", "NotDeclared")', output)

    def test_bad_order_and_corrupt_data(self):
        source = fixture([("one", "int", "int value"), ("two", "void", "")])
        first = "TVP_Stub_" + hashlib.md5(b"one").hexdigest()
        second = "TVP_Stub_" + hashlib.md5(b"two").hexdigest()
        broken = source.replace("{" + first + "," + second + "}", "{" + second + "," + first + "}")
        with self.assertRaisesRegex(ValueError, "hash mismatch"):
            generator.generate(broken, [])
        with self.assertRaises(zlib.error):
            generator.generate(source.replace("0x78", "0x00", 1), [])


if __name__ == "__main__":
    unittest.main()
