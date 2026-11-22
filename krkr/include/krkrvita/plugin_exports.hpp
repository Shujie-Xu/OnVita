// What the engine's table of plugin-callable functions (Kirikiri's generated FuncStubs.cpp) needs and
// this engine does not declare. The table is built for x86 plugins; see src/engine/x86/x86_plugin.cpp.
#pragma once
#include "tjsCommHead.h"
#include "ThreadIntf.h"
#include <cstdlib>

#define __stdcall

void TVPAddExportFunction(const char* name, void* function);
void TVPAddExportFunction(const tjs_char* name, void* function);
void TVPThrowPluginUnboundFunctionError(const char* name);
void TVPThrowPluginUnboundFunctionError(const tjs_char* name);
inline void* TVP_realloc(void* block, size_t size) { return std::realloc(block, size); }

// Functions of the Windows engine that have no counterpart here. A plugin may ask for them; calling
// one raises a script error.
struct IDirect3D9;
struct IStream;
typedef void* HWND;
struct iTVPScanLineProvider;
typedef void* TVP_THREAD_PARAM;
typedef void* tTVPCreateDSFilter;
iTJSTextReadStream* TVPCreateTextStreamForReadByEncoding(const ttstr&, const ttstr&, const ttstr&);
tTJSBinaryStream* TVPCreateBinaryStreamAdapter(IStream*);
bool TVPGetFileVersionOf(const wchar_t*, tjs_int&, tjs_int&, tjs_int&, tjs_int&);
void TVPBeginThreadTask(tjs_int);
void TVPExecThreadTask(TVP_THREAD_TASK_FUNC, TVP_THREAD_PARAM);
void TVPEndThreadTask();
HWND TVPGetApplicationWindowHandle();
void TVPRegisterAcceleratorKey(HWND, char, short, short);
void TVPUnregisterAcceleratorKey(HWND, short);
void TVPDeleteAcceleratorKeyTable(HWND);
void TVPEnsureDirect3DObject();
IDirect3D9* TVPGetDirect3DObjectNoAddRef();
iTVPScanLineProvider* TVPSLPLoadImage(const ttstr&, tjs_int, tjs_uint32, tjs_uint, tjs_uint);
void TVPRegisterDSVideoCodec(const ttstr&, void*, tTVPCreateDSFilter, tTVPCreateDSFilter, tTVPCreateDSFilter, void*);
void TVPUnregisterDSVideoCodec(const ttstr&, void*, tTVPCreateDSFilter, tTVPCreateDSFilter, tTVPCreateDSFilter, void*);
