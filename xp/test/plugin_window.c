#define WIN32_LEAN_AND_MEAN
#define UNICODE
#include <windows.h>
#include <commdlg.h>
#include <mmsystem.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
#define WM_PING (WM_APP + 1)

static HINSTANCE module;
static unsigned events;
static int init_dialog_calls;
static DWORD timer_tls;
static RECT painted;
static WNDPROC original_proc;

BOOL WINAPI DllMain(HINSTANCE instance, DWORD why, LPVOID reserved) {
    (void)reserved;
    if (why == DLL_PROCESS_ATTACH) {
        module = instance;
        timer_tls = TlsAlloc();
        return timer_tls != TLS_OUT_OF_INDEXES;
    }
    if (why == DLL_THREAD_ATTACH) TlsSetValue(timer_tls, (LPVOID)1);
    if (why == DLL_PROCESS_DETACH) TlsFree(timer_tls);
    return TRUE;
}

static LRESULT CALLBACK window_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCCREATE:
        if (((CREATESTRUCTW*)lp)->lpCreateParams != &events || events) return FALSE;
        events |= 1;
        break;
    case WM_CREATE:
        if (((CREATESTRUCTW*)lp)->hInstance != module || events != 1) return -1;
        events |= 2;
        break;
    case WM_PING:
        events |= wp == 42 ? 4 : 8;
        return wp + lp;
    case WM_TIMER:
        if (wp == 19 && KillTimer(window, wp)) events |= 16;
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        if (dc && EndPaint(window, &paint)) {
            painted = paint.rcPaint;
            events |= 32;
        }
        return 0;
    }
    case WM_DESTROY: events |= 64; break;
    case WM_NCDESTROY: events |= 128; break;
    }
    return DefWindowProcW(window, msg, wp, lp);
}

static LRESULT CALLBACK subclass_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    return CallWindowProcW(original_proc, window, msg, wp, lp);
}

static void CALLBACK multimedia_timer(UINT id, UINT msg, DWORD_PTR context, DWORD_PTR a, DWORD_PTR b) {
    (void)id; (void)msg; (void)a; (void)b;
    if (TlsGetValue(timer_tls) == (LPVOID)1) SetEvent((HANDLE)context);
}

static INT_PTR CALLBACK dialog_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    (void)window; (void)wp; (void)lp;
    if (msg == WM_INITDIALOG) ++init_dialog_calls;
    return FALSE;
}

static DWORD WINAPI send_from_worker(void* param) {
    HWND window = param;
    if (SendMessageW(window, WM_PING, 42, 17) != 59) return 1;
    return !PostMessageW(window, WM_PING, 11, 7);
}

__declspec(dllexport) int xp_window(void) {
    static const WCHAR class_name[] = L"XPTestWindow";
    WCHAR text[32];
    HCURSOR cursor = LoadCursorW(module, MAKEINTRESOURCEW(101));
    CHECK(cursor && cursor == LoadImageW(module, MAKEINTRESOURCEW(101), IMAGE_CURSOR, 0, 0, LR_SHARED));
    CHECK(LoadCursorW(NULL, IDC_ARROW) && !LoadCursorW(module, MAKEINTRESOURCEW(999)));
    CHECK(LoadStringW(module, 7, text, 32) == 8 && lstrcmpW(text, L"xp works") == 0);
    LPCWSTR resource_text = NULL;
    CHECK(LoadStringW(module, 7, (LPWSTR)&resource_text, 0) == 8 && resource_text[0] == L'x');
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(12));
    CHECK(resource && SizeofResource(module, resource) == 20 && LockResource(LoadResource(module, resource)));
    HBITMAP shared = LoadImageW(module, MAKEINTRESOURCEW(102), IMAGE_BITMAP, 0, 0, LR_SHARED);
    CHECK(shared);
    for (int i = 0; i < 520; ++i)
        CHECK(LoadImageW(module, MAKEINTRESOURCEW(102), IMAGE_BITMAP, 0, 0, LR_SHARED) == shared);

    WNDCLASSEXA ansi = {.cbSize = sizeof ansi, .lpfnWndProc = DefWindowProcA,
                       .hInstance = module, .lpszClassName = "XPAnsiWindow"};
    CHECK(RegisterClassExA(&ansi));
    HWND ansi_window = CreateWindowExA(0, ansi.lpszClassName, "", WS_OVERLAPPED,
                                       0, 0, 10, 10, NULL, NULL, module, NULL);
    CHECK(ansi_window);
    original_proc = (WNDPROC)SetWindowLongW(ansi_window, GWL_WNDPROC, (LONG)subclass_proc);
    CHECK(original_proc && SendMessageW(ansi_window, WM_SETTEXT, 0, (LPARAM)L"forwarded"));
    CHECK(SendMessageW(ansi_window, WM_GETTEXT, 32, (LPARAM)text) == 9 && lstrcmpW(text, L"forwarded") == 0);
    CHECK(SetWindowLongW(ansi_window, GWL_WNDPROC, (LONG)original_proc) == (LONG)subclass_proc);
    CHECK(SendMessageW(ansi_window, WM_GETTEXT, 32, (LPARAM)text) == 9 && lstrcmpW(text, L"forwarded") == 0);
    CHECK(DestroyWindow(ansi_window) && UnregisterClassA(ansi.lpszClassName, module));

    WNDCLASSEXW wc = {.cbSize = sizeof wc, .lpfnWndProc = window_proc, .cbWndExtra = 8,
                     .hInstance = module, .hCursor = cursor, .lpszClassName = class_name};
    ATOM atom = RegisterClassExW(&wc);
    CHECK(atom && !RegisterClassExW(&wc));
    WNDCLASSEXW registered = {.cbSize = sizeof registered};
    CHECK(GetClassInfoExW(module, class_name, &registered) && registered.lpfnWndProc == window_proc);
    HWND window = CreateWindowExW(0, MAKEINTRESOURCEW(atom), L"title", WS_OVERLAPPED,
                                  20, 30, 100, 50, NULL, NULL, module, &events);
    CHECK(window && events == 3 && IsWindow(window) && !IsWindowVisible(window));
    CHECK(IsWindow(GetDesktopWindow()) && GetSystemMetrics(SM_CXSCREEN) == 960 && GetSystemMetrics(SM_CYSCREEN) == 544);
    CHECK(GetWindowTextW(window, text, 32) == 5 && lstrcmpW(text, L"title") == 0);
    CHECK(SendMessageA(window, WM_SETTEXT, 0, (LPARAM)"ANSI") && GetWindowTextLengthW(window) == 4);
    CHECK(SetWindowTextW(window, L"new") && FindWindowExW(NULL, NULL, class_name, L"new") == window);
    CHECK(!SetWindowLongW(window, 4, 123) && GetWindowLongW(window, 4) == 123);
    CHECK(!SetWindowLongW(window, GWL_USERDATA, 456) && GetWindowLongW(window, GWL_USERDATA) == 456);
    CHECK(SetPropA(window, "property", (HANDLE)987) && GetPropA(window, "property") == (HANDLE)987);
    CHECK(RemovePropA(window, "property") == (HANDLE)987 && !GetPropA(window, "property"));
    CHECK(SendMessageW(window, WM_PING, 42, 17) == 59 && events == 7);

    CHECK(PostMessageW(window, WM_PING, 9, 3));
    HANDLE ready = CreateEventW(NULL, TRUE, TRUE, NULL);
    CHECK(ready && MsgWaitForMultipleObjects(1, &ready, TRUE, 0, QS_POSTMESSAGE) == WAIT_OBJECT_0);
    CHECK(CloseHandle(ready));
    MSG msg;
    CHECK(PeekMessageW(&msg, window, WM_PING, WM_PING, PM_NOREMOVE) && msg.wParam == 9);
    CHECK(MsgWaitForMultipleObjects(0, NULL, FALSE, 0, QS_POSTMESSAGE) == WAIT_TIMEOUT);
    CHECK(GetQueueStatus(QS_POSTMESSAGE) == (QS_POSTMESSAGE << 16));
    CHECK(GetMessageW(&msg, window, WM_PING, WM_PING) == TRUE && DispatchMessageW(&msg) == 12);
    CHECK(!PeekMessageW(&msg, window, WM_PING, WM_PING, PM_REMOVE) && (events & 8));
    HANDLE worker = CreateThread(NULL, 0, send_from_worker, window, 0, NULL);
    CHECK(worker && GetMessageW(&msg, window, WM_PING, WM_PING) == TRUE && DispatchMessageW(&msg) == 18);
    CHECK(WaitForSingleObject(worker, 1000) == WAIT_OBJECT_0 && CloseHandle(worker));
    CHECK(SetTimer(window, 19, 10, NULL) == 19);
    CHECK(MsgWaitForMultipleObjects(0, NULL, FALSE, 500, QS_TIMER) == WAIT_OBJECT_0);
    CHECK(GetQueueStatus(QS_TIMER) == ((QS_TIMER << 16) | QS_TIMER));
    CHECK(GetQueueStatus(QS_TIMER) == (QS_TIMER << 16));
    CHECK(GetMessageW(&msg, window, WM_TIMER, WM_TIMER) == TRUE && msg.message == WM_TIMER);
    DispatchMessageW(&msg);
    CHECK((events & 16) && !KillTimer(window, 19));
    RECT invalid = {0, 0, 40, 20}, disjoint = {50, 0, 60, 20}, strip = {0, 0, 8, 20};
    CHECK(InvalidateRect(window, &invalid, TRUE));
    CHECK(RedrawWindow(window, &disjoint, NULL, RDW_VALIDATE));
    CHECK(RedrawWindow(window, &strip, NULL, RDW_VALIDATE));
    CHECK(UpdateWindow(window) && (events & 32));
    CHECK(painted.left == 8 && painted.top == 0 && painted.right == 40 && painted.bottom == 20);

    HMENU menu = CreateMenu(), popup = CreatePopupMenu();
    CHECK(menu && popup && SetMenu(window, menu) && GetMenu(window) == menu);
    MENUITEMINFOW item = {.cbSize = sizeof item, .fMask = MIIM_ID | MIIM_STRING | MIIM_SUBMENU,
                          .wID = 57, .dwTypeData = L"menu", .hSubMenu = popup};
    CHECK(InsertMenuItemW(menu, 0, TRUE, &item) && GetMenuItemCount(menu) == 1);
    item.dwTypeData = text;
    item.cch = 32;
    CHECK(GetMenuItemInfoW(menu, 0, TRUE, &item) && item.wID == 57 && item.hSubMenu == popup);
    CHECK(lstrcmpW(text, L"menu") == 0 && EnableMenuItem(menu, 0, MF_BYPOSITION | MF_GRAYED) == 0);
    CHECK(DeleteMenu(menu, 0, MF_BYPOSITION) && GetMenuItemCount(popup) == -1);

    HDC dc = GetDC(window);
    CHECK(dc && GetDeviceCaps(dc, BITSPIXEL) == 32);
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, 8, 4);
    CHECK(memory && bitmap);
    BITMAP object;
    HBITMAP mono = CreateCompatibleBitmap(memory, 8, 4);
    CHECK(mono && GetObjectW(mono, sizeof object, &object) == sizeof object && object.bmBitsPixel == 1);
    CHECK(DeleteObject(mono));
    HGDIOBJ previous = SelectObject(memory, bitmap);
    HBITMAP color = CreateCompatibleBitmap(memory, 4, 2);
    CHECK(color && GetObjectW(color, sizeof object, &object) == sizeof object && object.bmBitsPixel == 32);
    CHECK(DeleteObject(color));
    CHECK(previous && GetObjectW(bitmap, sizeof object, &object) == sizeof object && object.bmWidth == 8);
    CHECK(SelectObject(memory, previous) == bitmap && DeleteObject(bitmap));
    CHECK(DeleteDC(memory) && ReleaseDC(window, dc));

    CHECK(DialogBoxParamW(module, MAKEINTRESOURCEW(104), window, dialog_proc, 0) == IDCANCEL);
    CHECK(!init_dialog_calls && !CreateDialogParamW(module, MAKEINTRESOURCEW(104), window, dialog_proc, 0));
    OPENFILENAMEW file = {.lStructSize = sizeof file, .hwndOwner = window};
    CHECK(!GetOpenFileNameW(&file) && !CommDlgExtendedError());
    CHECK(MessageBoxW(window, L"Headless default button", L"xp", MB_YESNO | MB_DEFBUTTON2) == IDNO);

    HANDLE timer_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    CHECK(timer_event && timeSetEvent(10, 1, (LPTIMECALLBACK)timer_event, 0, TIME_CALLBACK_EVENT_SET));
    CHECK(WaitForSingleObject(timer_event, 1000) == WAIT_OBJECT_0);
    CHECK(timeSetEvent(10, 1, multimedia_timer, (DWORD_PTR)timer_event, TIME_CALLBACK_FUNCTION));
    CHECK(WaitForSingleObject(timer_event, 1000) == WAIT_OBJECT_0 && CloseHandle(timer_event));

    CHECK(DestroyWindow(window) && !IsWindow(window) && (events & 192) == 192);
    CHECK(GetMenuItemCount(menu) == -1 && UnregisterClassW(class_name, module));
    PostQuitMessage(13);
    CHECK(GetMessageW(&msg, NULL, 0, 0) == 0 && msg.message == WM_QUIT && msg.wParam == 13);
    return 0;
}
