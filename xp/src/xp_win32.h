// Internal ABI helpers shared by the Win32 service tables.
#pragma once
#include "xp_internal.h"

#define GUEST(p) ((uint32_t)(uintptr_t)(p))
#define A(i) (args[i])
#define P(i) ((void*)(uintptr_t)A(i))
#define W(i) ((const uint16_t*)P(i))
#define FN(name) static uint64_t name(uint32_t* args __attribute__((unused)), void* user __attribute__((unused)))
#define API(name, n) {#name, name, n, 0, 0}
#define ALIAS(name, fn, n) {#name, fn, n, 0, 0}
#define CRT(name, fn, n) {#name, fn, n, XP_CDECL, 0}
#define END {NULL, NULL, 0, 0, 0}

typedef struct {
    const char* name;
    xp_host_fn fn;
    uint8_t nargs, convention;
    uint32_t address;
} xp_win_api;

extern xp_win_api xp_memory_api[], xp_sync_api[], xp_files_api[], xp_text_api[], xp_crt_api[], xp_module_api[];
extern xp_win_api xp_com_api[], xp_automation_api[], xp_registry_api[], xp_user_api[];
extern xp_win_api gp_geom_api[], gp_paint_api[], gp_image_api[], gp_graphics_api[], gp_text_api[];
extern xp_win_api xp_user_desktop_api[], xp_gdi_api[], xp_shell_api[], xp_dialog_api[], xp_winmm_api[];
extern xp_win_api xp_xinput_api[], xp_xinput_enable_api[], xp_xinput_dsound_api[],
                  xp_xinput_extended_api[], xp_xinput_audio_api[], xp_dinput_api[];
enum {
    WIN_FILE_NOT_FOUND = 2, WIN_PATH_NOT_FOUND = 3, WIN_ACCESS_DENIED = 5, WIN_INVALID_HANDLE = 6,
    WIN_NOT_ENOUGH_MEMORY = 8, WIN_NO_MORE_FILES = 18, WIN_SHARING_VIOLATION = 32,
    WIN_NOT_SUPPORTED = 50, WIN_FILE_EXISTS = 80, WIN_INVALID_PARAMETER = 87,
    WIN_DISK_FULL = 112, WIN_INSUFFICIENT_BUFFER = 122, WIN_MOD_NOT_FOUND = 126,
    WIN_PROC_NOT_FOUND = 127, WIN_NEGATIVE_SEEK = 131, WIN_DIR_NOT_EMPTY = 145,
    WIN_ALREADY_EXISTS = 183, WIN_ENVVAR_NOT_FOUND = 203, WIN_MORE_DATA = 234,
    WIN_NOT_OWNER = 288, WIN_INVALID_ADDRESS = 487, WIN_NO_UNICODE_TRANSLATION = 1113,
    WIN_CALL_NOT_IMPLEMENTED = 120
};

void xp_set_error(uint32_t error);
uint32_t xp_error(uint32_t error, uint32_t result);
uint32_t xp_errno(int error);
size_t xp_wlen(const uint16_t* s);
int xp_to_wide(uint32_t cp, uint32_t flags, const char* src, int len, uint16_t* dst, int cap);
int xp_from_wide(uint32_t cp, uint32_t flags, const uint16_t* src, int len, char* dst, int cap,
                 const char* fallback, int32_t* substituted);
char* xp_utf8(const uint16_t* name);
uint16_t* xp_widen(uint32_t cp, const char* name, int len, int* nout);
uint16_t xp_case(uint16_t ch, int upper);
char* xp_path(const char* name, uint32_t cp);
char* xp_file_path(const void* name, int wide);

enum { XP_FILE = 1, XP_FIND, XP_EVENT, XP_MUTEX, XP_THREAD, XP_SEMAPHORE, XP_REGKEY,
       XP_WINDOW, XP_MENU, XP_ACCEL, XP_ICON, XP_CURSOR, XP_DC, XP_BITMAP, XP_BRUSH, XP_FONT, XP_FONT_RESOURCE };
typedef struct xp_handle {
    unsigned type, refs;
    char* name;
    void (*destroy)(struct xp_handle*);
} xp_handle;
uint32_t xp_handle_new(xp_handle* h, unsigned type, void (*destroy)(xp_handle*));
uint32_t xp_handle_named(const char* name, unsigned type, uint32_t* error);
xp_handle* xp_handle_get(uint32_t id, unsigned type);
void xp_handle_put(xp_handle* h);
int xp_handle_close(uint32_t id, unsigned type);

uint64_t xp_ticks(void);
uint32_t xp_wait_for(uint32_t count, const uint32_t* handles, int all, uint32_t ms);
const void* xp_resource(uint32_t module, uint32_t type, uint32_t name, uint32_t* size);
uint32_t xp_create_menu(int system);
int xp_destroy_menu(uint32_t id);
uint32_t xp_load_bitmap(uint32_t module, uint32_t name, uint32_t flags);
uint64_t xp_fill_rect(uint32_t* args, void* user);
uint32_t xp_create_dc(uint32_t window);
int xp_release_dc(uint32_t dc, uint32_t window);
int xp_window_rect(uint32_t window, int32_t out[4]);
void xp_user_thread_exit(uint32_t thread);
uint32_t xp_get_proc(uint32_t module, const char* name);
uint16_t xp_u16(const void* ptr);
uint32_t xp_u32(const void* ptr);
int xp_pe_map(xp_module* m, const uint8_t* image, size_t length, int mapped);
void xp_pe_unmap(xp_module* m);
int xp_pe_bind(const xp_module* m, xp_resolver resolve, int resolve_ordinals);
void* xp_pe_rva(const xp_module* m, uint32_t rva, uint32_t size);
const char* xp_pe_string(const xp_module* m, uint32_t rva);
uint32_t xp_pe_directory(const xp_module* m, unsigned index, uint32_t* size);
uint32_t xp_pe_export(const xp_module* m, const char* name, const char** forward);
uint32_t xp_system_proc(uint32_t module, const char* name);
uint32_t xp_system_module(const char* dll);
const char* xp_system_name(uint32_t module);
uint32_t xp_heap_process(void);
enum { XP_PAGE_SIZE = 4096 };
int xp_record_image(const xp_module* m, const uint8_t* protection, uint32_t pages);
void xp_forget_image(const xp_module* m);
void xp_fls_cleanup(void);
int xp_dll_thread_notify(uint32_t reason);
