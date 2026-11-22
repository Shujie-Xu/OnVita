// Headless User32 window tree and per-thread message queues.
#include "xp_win32.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
    DESKTOP = 0x80, MESSAGE_ONLY = (uint32_t)-3,
    INVALID_WINDOW = 1400, CLASS_EXISTS = 1410, CLASS_MISSING = 1411, CLASS_HAS_WINDOWS = 1412,
    WS_CHILD = 0x40000000, WS_VISIBLE = 0x10000000,
    WS_DISABLED = 0x08000000, WS_MINIMIZE = 0x20000000, WS_MAXIMIZE = 0x01000000,
    WM_CREATE = 1, WM_DESTROY = 2, WM_MOVE = 3, WM_SIZE = 5, WM_SETFOCUS = 7, WM_KILLFOCUS = 8,
    WM_ENABLE = 10, WM_SETTEXT = 12, WM_GETTEXT = 13, WM_GETTEXTLENGTH = 14, WM_PAINT = 15,
    WM_CLOSE = 16, WM_QUIT = 18, WM_ERASEBKGND = 20, WM_SHOWWINDOW = 24,
    WM_NCCREATE = 0x81, WM_NCDESTROY = 0x82, WM_TIMER = 0x113, WM_CAPTURECHANGED = 0x215,
    QS_POSTMESSAGE = 8, QS_TIMER = 16, QS_PAINT = 32, QS_SENDMESSAGE = 64, QS_ALLPOSTMESSAGE = 256,
    SCREEN_W = 960, SCREEN_H = 544
};

typedef struct { int32_t x, y; } point;
typedef struct { int32_t left, top, right, bottom; } rect;
typedef struct { uint32_t length, flags, show; point min, max; rect normal; } placement;
typedef struct {
    uint32_t size, style, proc;
    int32_t class_extra, window_extra;
    uint32_t instance, icon, cursor, brush, menu, name, small_icon;
} class_info;
typedef struct win_class {
    struct win_class* next;
    class_info info;
    uint16_t *name, *menu;
    uint32_t atom, count;
    int wide;
} win_class;
typedef struct property {
    struct property* next;
    uint32_t atom, value;
    uint16_t name[];
} property;
typedef struct proc_token {
    struct proc_token* next;
    uint32_t proc;
    int wide;
} proc_token;
typedef struct scroll_info {
    uint32_t size, mask;
    int32_t min, max;
    uint32_t page;
    int32_t pos, track;
} scroll_info;
typedef struct window {
    xp_handle handle;
    struct window* next;
    win_class* cls;
    property* props;
    uint16_t* text;
    uint32_t id, thread, parent, owner, menu, system_menu, control, instance, proc, style, exstyle, data;
    rect bounds, invalid;
    uint32_t placement_flags;
    point min_pos, max_pos;
    scroll_info scroll[3];
    int wide, destroying, dirty, erase;
    uint32_t extra[];
} window;

typedef struct { uint32_t hwnd, msg, wp, lp, time; point pt; } message;
typedef struct posted { struct posted* next; message msg; } posted;
typedef struct sent {
    struct sent* next;
    uint32_t args[4], result;
    int wide, done;
} sent;
typedef struct timer {
    struct timer* next;
    uint32_t hwnd, id, period, proc;
    uint64_t due;
    int announced;
} timer;
typedef struct queue {
    struct queue* next;
    uint32_t thread, focus, capture, changed, count;
    posted *head, *tail;
    sent* sends;
    timer* timers;
} queue;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static win_class* classes;
static window* windows;
static queue* queues;
static proc_token* proc_tokens;
static uint32_t next_atom = 0xc000, foreground, next_timer = 1;
static point cursor;
static const rect screen = {0, 0, SCREEN_W, SCREEN_H};

static uint64_t ms_now(void) { return xp_ticks() / 1000000; }

static int equal_name(const uint16_t* a, const uint16_t* b) {
    while (*a && xp_case(*a, 1) == xp_case(*b, 1)) { ++a; ++b; }
    return xp_case(*a, 1) == xp_case(*b, 1);
}

static uint16_t* copy_text(uint32_t ptr, int wide) {
    if (!ptr) return calloc(1, sizeof(uint16_t));
    if (!wide) return xp_widen(0, (const void*)(uintptr_t)ptr, -1, NULL);
    const uint16_t* text = (const void*)(uintptr_t)ptr;
    size_t size = (xp_wlen(text) + 1) * sizeof *text;
    uint16_t* copy = malloc(size);
    if (copy) memcpy(copy, text, size);
    return copy;
}

static uint32_t write_text(const uint16_t* text, void* out, uint32_t cap, int wide) {
    if (!out || !cap) return 0;
    uint32_t len = xp_wlen(text);
    if (wide) {
        if (len >= cap) len = cap - 1;
        memcpy(out, text, len * 2);
        ((uint16_t*)out)[len] = 0;
        return len;
    }
    if (len >= cap) len = cap - 1; // XP's ANSI code page is single-byte.
    int n = len ? xp_from_wide(0, 0, text, len, out, cap - 1, NULL, NULL) : 0;
    ((char*)out)[n] = 0;
    return n;
}

static window* find_window(uint32_t id) {
    for (window* w = windows; w; w = w->next) if (w->id == id) return w;
    return NULL;
}

static window* window_arg(uint32_t id) {
    window* w = find_window(id);
    if (!w) xp_set_error(INVALID_WINDOW);
    return w;
}

static win_class* find_class(uint32_t instance, uint32_t atom, const uint16_t* name) {
    win_class* global = NULL;
    for (win_class* c = classes; c; c = c->next) {
        if (atom ? c->atom != atom : !name || !equal_name(c->name, name)) continue;
        if (c->info.instance == instance || atom) return c;
        if (c->info.style & 0x4000) global = c; // CS_GLOBALCLASS
    }
    return global;
}

static uint32_t register_class(const class_info* info, int wide) {
    if (!info || info->size != sizeof *info || !info->proc || info->name <= UINT16_MAX ||
        info->window_extra < 0 || info->class_extra < 0) return xp_error(WIN_INVALID_PARAMETER, 0);
    win_class* c = calloc(1, sizeof *c);
    if (!c) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    c->info = *info;
    c->wide = wide;
    c->name = copy_text(info->name, wide);
    if (info->menu > UINT16_MAX) c->menu = copy_text(info->menu, wide);
    uint32_t error = 0;
    pthread_mutex_lock(&lock);
    win_class* old = c->name ? find_class(info->instance, 0, c->name) : NULL;
    if (!c->name || (info->menu > UINT16_MAX && !c->menu) || next_atom > UINT16_MAX)
        error = WIN_NOT_ENOUGH_MEMORY;
    else if (old && (old->info.instance == info->instance || (info->style & 0x4000)))
        error = CLASS_EXISTS;
    else {
        c->atom = next_atom++;
        c->next = classes;
        classes = c;
    }
    uint32_t atom = c->atom;
    pthread_mutex_unlock(&lock);
    if (error) { free(c->name); free(c->menu); free(c); return xp_error(error, 0); }
    return atom;
}

static uint32_t unregister_class(uint32_t id, uint32_t instance, int wide) {
    uint16_t* name = id > UINT16_MAX ? copy_text(id, wide) : NULL;
    pthread_mutex_lock(&lock);
    win_class** link = &classes;
    while (*link) {
        win_class* c = *link;
        if (c->info.instance == instance &&
            (name ? equal_name(c->name, name) : c->atom == id)) break;
        link = &c->next;
    }
    win_class* c = *link;
    uint32_t error = !c ? CLASS_MISSING : c->count ? CLASS_HAS_WINDOWS : 0;
    if (!error) *link = c->next;
    pthread_mutex_unlock(&lock);
    free(name);
    if (error) return xp_error(error, 0);
    free(c->name); free(c->menu); free(c);
    return 1;
}

static queue* find_queue(uint32_t thread, int create) {
    for (queue* q = queues; q; q = q->next) if (q->thread == thread) return q;
    if (!create) return NULL;
    queue* q = calloc(1, sizeof *q);
    if (q) {
        q->thread = thread;
        q->next = queues;
        queues = q;
    }
    return q;
}

// An HWND never owns an HDC returned to the caller. ReleaseDC/EndPaint release those handles.
static void free_window(xp_handle* h) {
    window* w = (window*)h;
    while (w->props) {
        property* p = w->props;
        w->props = p->next;
        free(p);
    }
    if (w->menu) xp_destroy_menu(w->menu);
    if (w->system_menu) xp_destroy_menu(w->system_menu);
    free(w->text);
    free(w);
}

static void unlink_window(window* w) {
    window** link = &windows;
    while (*link != w) link = &(*link)->next;
    *link = w->next;
    --w->cls->count;
    if (foreground == w->id) foreground = 0;
    queue* q = find_queue(w->thread, 0);
    if (q->focus == w->id) q->focus = 0;
    if (q->capture == w->id) q->capture = 0;
    timer** t = &q->timers;
    while (*t) {
        if ((*t)->hwnd != w->id) { t = &(*t)->next; continue; }
        timer* dead = *t;
        *t = dead->next;
        free(dead);
    }
    for (window* child = windows; child; child = child->next) {
        if (child->parent == w->id) child->parent = DESKTOP;
        if (child->owner == w->id) child->owner = 0;
    }
    xp_handle_close(w->id, XP_WINDOW);
}

void xp_user_thread_exit(uint32_t thread) {
    pthread_mutex_lock(&lock);
    queue** link = &queues;
    while (*link && (*link)->thread != thread) link = &(*link)->next;
    queue* q = *link;
    if (q) {
        for (window* w = windows, *next; w; w = next) {
            next = w->next;
            if (w->thread == thread) unlink_window(w);
        }
        *link = q->next;
        while (q->head) { posted* m = q->head; q->head = m->next; free(m); }
        while (q->timers) { timer* t = q->timers; q->timers = t->next; free(t); }
        for (sent* s = q->sends; s; s = s->next) s->done = 1;
        free(q);
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&lock);
}

static uint32_t send_message(uint32_t id, uint32_t msg, uint32_t wp, uint32_t lp, int wide);
static uint32_t destroy_window(uint32_t id, int send_destroy);

static uint32_t default_proc(uint32_t id, uint32_t msg, uint32_t wp, uint32_t lp, int wide) {
    if (msg == WM_NCCREATE) return 1;
    if (msg == WM_CLOSE) { destroy_window(id, 1); return 0; }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg != WM_SETTEXT && msg != WM_GETTEXT && msg != WM_GETTEXTLENGTH && msg != WM_PAINT) return 0;
    uint32_t result = 0;
    uint16_t* text = msg == WM_SETTEXT ? copy_text(lp, wide) : NULL;
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (w) switch (msg) {
    case WM_SETTEXT:
        if (text) { free(w->text); w->text = text; text = NULL; result = 1; }
        else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
        break;
    case WM_GETTEXT: result = write_text(w->text, (void*)(uintptr_t)lp, wp, wide); break;
    case WM_GETTEXTLENGTH: result = xp_wlen(w->text); break;
    case WM_PAINT: w->dirty = w->erase = 0; break;
    }
    pthread_mutex_unlock(&lock);
    free(text);
    return result;
}

static uint32_t invoke_proc(uint32_t proc, const uint32_t* args, int from_wide, int to_wide) {
    uint32_t result = 0;
    if (from_wide == to_wide || (A(1) != WM_SETTEXT && A(1) != WM_GETTEXT) || !A(3)) {
        return xp_callv(proc, &result, 4, args) ? result : 0;
    }
    uint32_t converted[] = {A(0), A(1), A(2), 0};
    if (A(1) == WM_SETTEXT) {
        uint16_t* text = copy_text(A(3), from_wide);
        if (!text) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
        char* ansi = to_wide ? NULL : malloc(xp_wlen(text) + 1);
        if (to_wide || ansi) {
            if (ansi) write_text(text, ansi, xp_wlen(text) + 1, 0);
            converted[3] = to_wide ? GUEST(text) : GUEST(ansi);
            xp_callv(proc, &result, 4, converted);
        } else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
        free(ansi);
        free(text);
    } else if (A(2)) {
        void* buf = calloc(A(2), to_wide ? 2 : 1);
        if (!buf) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
        converted[3] = GUEST(buf);
        if (xp_callv(proc, &result, 4, converted) && result) {
            if (to_wide) {
                ((uint16_t*)buf)[A(2) - 1] = 0;
                result = write_text(buf, P(3), A(2), 0);
            } else {
                ((char*)buf)[A(2) - 1] = 0;
                int n = xp_to_wide(0, 0, buf, -1, P(3), A(2));
                result = n > 0 ? n - 1 : 0;
            }
        } else if (from_wide) *(uint16_t*)P(3) = 0;
        else *(char*)P(3) = 0;
        free(buf);
    }
    return result;
}

static void pump_sent(queue* q) {
    while (q->sends) {
        sent* s = q->sends;
        q->sends = s->next;
        pthread_mutex_unlock(&lock);
        s->result = send_message(s->args[0], s->args[1], s->args[2], s->args[3], s->wide);
        pthread_mutex_lock(&lock);
        s->done = 1;
        pthread_cond_broadcast(&changed);
    }
}

static uint32_t send_message(uint32_t id, uint32_t msg, uint32_t wp, uint32_t lp, int wide) {
    if (id == DESKTOP) return 0;
    uint32_t thread = xp_thread_id();
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (!w) { pthread_mutex_unlock(&lock); return 0; }
    uint32_t args[] = {id, msg, wp, lp};
    if (w->thread != thread) {
        queue* self = find_queue(thread, 1);
        queue* target = find_queue(w->thread, 0);
        if (!self) { pthread_mutex_unlock(&lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, 0); }
        sent s = {.args = {id, msg, wp, lp}, .wide = wide};
        sent** tail = &target->sends;
        while (*tail) tail = &(*tail)->next;
        *tail = &s;
        target->changed |= QS_SENDMESSAGE;
        pthread_cond_broadcast(&changed);
        while (!s.done) {
            pump_sent(self);
            if (!s.done) pthread_cond_wait(&changed, &lock);
        }
        pthread_mutex_unlock(&lock);
        return s.result;
    }
    uint32_t proc = w->proc;
    int target_wide = w->wide;
    pthread_mutex_unlock(&lock);
    return invoke_proc(proc, args, wide, target_wide);
}

static uint32_t create_window(uint32_t* args, int wide) {
    uint32_t atom = A(1) <= UINT16_MAX ? A(1) : 0;
    uint16_t* name = atom ? NULL : copy_text(A(1), wide);
    uint16_t* text = copy_text(A(2), wide);
    if (!text || (!atom && !name)) {
        free(name); free(text);
        return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    }
    uint32_t thread = xp_thread_id(), error = 0;
    uint32_t parent = A(8) ? A(8) : DESKTOP;
    uint32_t owner = 0, style = A(3);
    pthread_mutex_lock(&lock);
    win_class* c = find_class(A(10), atom, name);
    if (!c) error = CLASS_MISSING;
    else if (parent != DESKTOP && parent != MESSAGE_ONLY && !find_window(parent)) error = INVALID_WINDOW;
    else if ((style & WS_CHILD) && !A(8)) error = 1406;
    if (parent != MESSAGE_ONLY && parent != DESKTOP && !(style & WS_CHILD)) {
        owner = parent;
        parent = DESKTOP;
    }
    window* w = error || !find_queue(thread, 1) ? NULL : calloc(1, sizeof *w + (uint32_t)c->info.window_extra);
    if (w) {
        w->cls = c; w->thread = thread; w->parent = parent; w->owner = owner;
        w->text = text; w->proc = c->info.proc; w->wide = c->wide;
        w->instance = A(10); w->style = style; w->exstyle = A(0);
        if (style & WS_CHILD) w->control = A(9);
        else w->menu = A(9);
        int32_t x = A(4) == 0x80000000 ? 0 : (int32_t)A(4);
        int32_t y = A(5) == 0x80000000 ? 0 : (int32_t)A(5);
        w->bounds = (rect){x, y, x + (A(6) == 0x80000000 ? SCREEN_W : A(6)),
                                y + (A(7) == 0x80000000 ? SCREEN_H : A(7))};
        w->min_pos = w->max_pos = (point){-1, -1};
        w->id = xp_handle_new(&w->handle, XP_WINDOW, free_window);
        if (w->id) {
            w->next = windows;
            windows = w;
            ++c->count;
        }
    }
    uint32_t id = w ? w->id : 0;
    int proc_wide = c ? c->wide : wide;
    pthread_mutex_unlock(&lock);
    if (!id) {
        free(w); free(name); free(text);
        return xp_error(error ? error : WIN_NOT_ENOUGH_MEMORY, 0);
    }
    char* ansi_name = NULL, *ansi_text = NULL;
    uint32_t create[] = {A(11), A(10), A(9), A(8), A(7), A(6), A(5), A(4), style, A(2), A(1), A(0)};
    if (wide != proc_wide) {
        if (proc_wide) {
            if (A(2)) create[9] = GUEST(text);
            if (name) create[10] = GUEST(name);
        } else {
            if (A(2)) ansi_text = malloc(xp_wlen(text) + 1);
            if (name) ansi_name = malloc(xp_wlen(name) + 1);
            if (ansi_text) { write_text(text, ansi_text, xp_wlen(text) + 1, 0); create[9] = GUEST(ansi_text); }
            if (ansi_name) { write_text(name, ansi_name, xp_wlen(name) + 1, 0); create[10] = GUEST(ansi_name); }
        }
    }
    // Keep CREATESTRUCT's converted strings independent of text that a WndProc may replace.
    uint16_t* create_text = !wide && proc_wide && A(2) ? copy_text(GUEST(text), 1) : NULL;
    if (create_text) create[9] = GUEST(create_text);
    int have_strings = wide == proc_wide ||
                       (proc_wide ? !A(2) || create_text : (!A(2) || ansi_text) && (!name || ansi_name));
    if (!have_strings || !send_message(id, WM_NCCREATE, 0, GUEST(create), proc_wide)) {
        destroy_window(id, 0);
        id = 0;
    } else if (send_message(id, WM_CREATE, 0, GUEST(create), proc_wide) == UINT32_MAX || *xp_last_failure()) {
        destroy_window(id, 1);
        id = 0;
    }
    if (id) {
        pthread_mutex_lock(&lock);
        if (!find_window(id)) id = 0;
        pthread_mutex_unlock(&lock);
    }
    free(create_text); free(ansi_name); free(ansi_text); free(name);
    return id;
}

static uint32_t destroy_window(uint32_t id, int send_destroy) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (!w || w->thread != xp_thread_id() || w->destroying) {
        int destroying = w && w->destroying;
        pthread_mutex_unlock(&lock);
        return destroying;
    }
    w->destroying = 1;
    int wide = w->wide;
    pthread_mutex_unlock(&lock);
    if (send_destroy) send_message(id, WM_DESTROY, 0, 0, wide);
    for (;;) {
        pthread_mutex_lock(&lock);
        uint32_t child = 0;
        for (window* c = windows; c; c = c->next) {
            if (!c->destroying && c->thread == w->thread && (c->parent == id || c->owner == id)) {
                child = c->id;
                break;
            }
        }
        pthread_mutex_unlock(&lock);
        if (!child) break;
        destroy_window(child, 1);
    }
    send_message(id, WM_NCDESTROY, 0, 0, wide);
    pthread_mutex_lock(&lock);
    unlink_window(w);
    pthread_mutex_unlock(&lock);
    return 1;
}

FN(RegisterClassExA) { return register_class(P(0), 0); }
FN(RegisterClassExW) { return register_class(P(0), 1); }
FN(UnregisterClassA) { return unregister_class(A(0), A(1), 0); }
FN(UnregisterClassW) { return unregister_class(A(0), A(1), 1); }
FN(CreateWindowExA) { return create_window(args, 0); }
FN(CreateWindowExW) { return create_window(args, 1); }
FN(DestroyWindow) { return destroy_window(A(0), 1); }
FN(DefWindowProcA) { return default_proc(A(0), A(1), A(2), A(3), 0); }
FN(DefWindowProcW) { return default_proc(A(0), A(1), A(2), A(3), 1); }
static void decode_proc(uint32_t* proc, int* wide) {
    for (proc_token* token = proc_tokens; token; token = token->next) {
        if (GUEST(token) != *proc) continue;
        *proc = token->proc;
        *wide = token->wide;
        return;
    }
}

static uint32_t encode_proc(uint32_t proc, int wide) {
    for (proc_token* token = proc_tokens; token; token = token->next)
        if (token->proc == proc && token->wide == wide) return GUEST(token);
    proc_token* token = malloc(sizeof *token);
    if (!token) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    *token = (proc_token){proc_tokens, proc, wide};
    proc_tokens = token;
    return GUEST(token);
}

static uint32_t call_window_proc(const uint32_t* args, int wide) {
    uint32_t proc = A(0);
    int target_wide = wide;
    if (!proc) return 0;
    pthread_mutex_lock(&lock);
    decode_proc(&proc, &target_wide);
    pthread_mutex_unlock(&lock);
    return invoke_proc(proc, args + 1, wide, target_wide);
}

FN(CallWindowProcA) { return call_window_proc(args, 0); }
FN(CallWindowProcW) { return call_window_proc(args, 1); }
FN(SendMessageA) { return send_message(A(0), A(1), A(2), A(3), 0); }
FN(SendMessageW) { return send_message(A(0), A(1), A(2), A(3), 1); }
FN(GetDesktopWindow) { return DESKTOP; }
FN(GetClassInfoExW) {
    if (!P(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint16_t* name = A(1) > UINT16_MAX ? copy_text(A(1), 1) : NULL;
    pthread_mutex_lock(&lock);
    win_class* c = find_class(A(0), A(1) <= UINT16_MAX ? A(1) : 0, name);
    if (c) {
        class_info info = c->info;
        info.name = GUEST(c->name);
        if (c->menu) info.menu = GUEST(c->menu);
        memcpy(P(2), &info, sizeof info);
    }
    pthread_mutex_unlock(&lock);
    free(name);
    return c ? 1 : xp_error(CLASS_MISSING, 0);
}
FN(GetClassNameW) {
    static const uint16_t desktop[] = {'#','3','2','7','6','9',0};
    pthread_mutex_lock(&lock);
    window* w = A(0) != DESKTOP ? window_arg(A(0)) : NULL;
    uint32_t n = w || A(0) == DESKTOP ? write_text(w ? w->cls->name : desktop, P(1), A(2), 1) : 0;
    pthread_mutex_unlock(&lock);
    return n;
}

static uint32_t window_long(uint32_t id, int32_t index, uint32_t value, int set, int wide) {
    uint32_t result = 0;
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (w) {
        uint32_t* slot = NULL;
        switch (index) {
        case -4:
            if (set && !value) {
                xp_set_error(WIN_INVALID_PARAMETER);
                break;
            }
            result = w->wide == wide ? w->proc : encode_proc(w->proc, w->wide);
            if (set && result) {
                decode_proc(&value, &wide);
                w->proc = value;
                w->wide = wide;
            }
            break;
        case -6: slot = &w->instance; break;
        case -8: slot = &w->owner; break;
        case -12: slot = &w->control; break;
        case -16: slot = &w->style; break;
        case -20: slot = &w->exstyle; break;
        case -21: slot = &w->data; break;
        default: break;
        }
        if (slot) {
            result = index == -8 && (w->style & WS_CHILD) ? w->parent : *slot;
            if (set) {
                if (index == -8 && ((w->style & WS_CHILD) || (value && !find_window(value)) || value == id)) {
                    result = xp_error(WIN_INVALID_PARAMETER, 0);
                } else {
                    *slot = value;
                }
            }
        } else if (index >= 0 && index <= w->cls->info.window_extra - 4) {
            unsigned char* p = (unsigned char*)w->extra + index;
            memcpy(&result, p, 4);
            if (set) memcpy(p, &value, 4);
        } else if (index != -4) xp_set_error(1413);
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(GetWindowLongA) { return window_long(A(0), A(1), 0, 0, 0); }
FN(GetWindowLongW) { return window_long(A(0), A(1), 0, 0, 1); }
FN(SetWindowLongA) { return window_long(A(0), A(1), A(2), 1, 0); }
FN(SetWindowLongW) { return window_long(A(0), A(1), A(2), 1, 1); }

FN(GetWindowTextW) { return send_message(A(0), WM_GETTEXT, A(2), A(1), 1); }
FN(GetWindowTextLengthW) { return send_message(A(0), WM_GETTEXTLENGTH, 0, 0, 1); }
FN(SetWindowTextW) { return send_message(A(0), WM_SETTEXT, 0, A(1), 1); }

static int is_child(uint32_t parent, uint32_t child) {
    for (window* w = find_window(child); w && (w->style & WS_CHILD); w = find_window(w->parent))
        if (w->parent == parent) return 1;
    return 0;
}

FN(IsChild) {
    pthread_mutex_lock(&lock);
    int result = A(0) && is_child(A(0), A(1));
    pthread_mutex_unlock(&lock);
    return result;
}

FN(GetParent) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    uint32_t result = !w ? 0 : (w->style & WS_CHILD) || w->parent == MESSAGE_ONLY ? w->parent : w->owner;
    pthread_mutex_unlock(&lock);
    return result;
}

FN(SetParent) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    uint32_t parent = A(1) ? A(1) : DESKTOP, result = 0;
    if (w) {
        window* ancestor = find_window(parent);
        if (!ancestor && parent != DESKTOP && parent != MESSAGE_ONLY) xp_set_error(INVALID_WINDOW);
        else {
            while (ancestor && ancestor != w) ancestor = find_window(ancestor->parent);
            if (ancestor) xp_set_error(WIN_INVALID_PARAMETER);
            else { result = w->parent; w->parent = parent; }
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

static window* sibling(uint32_t parent, uint32_t after) {
    int eligible = !after;
    for (window* w = windows; w; w = w->next) {
        if (w->parent != parent) continue;
        if (eligible) return w;
        eligible = after == w->id;
    }
    return NULL;
}

FN(FindWindowExW) {
    uint32_t parent = A(0) ? A(0) : DESKTOP;
    pthread_mutex_lock(&lock);
    window* w = sibling(parent, A(1));
    for (;;) {
        for (; w; w = sibling(parent, w->id)) {
            if (A(2) && (A(2) <= UINT16_MAX ? w->cls->atom != A(2) : !equal_name(w->cls->name, W(2)))) continue;
            if (W(3) && !equal_name(w->text, W(3))) continue;
            break;
        }
        if (w || A(0) || A(1) || parent == MESSAGE_ONLY) break;
        parent = MESSAGE_ONLY;
        w = sibling(parent, 0);
    }
    uint32_t id = w ? w->id : 0;
    pthread_mutex_unlock(&lock);
    return id;
}

FN(GetWindow) {
    pthread_mutex_lock(&lock);
    window* w = A(0) == DESKTOP ? NULL : window_arg(A(0));
    window* result = NULL;
    uint32_t owner = 0;
    if ((w || A(0) == DESKTOP) && A(1) == 5) result = sibling(A(0), 0);
    else if (w) {
        switch (A(1)) {
        case 0: result = sibling(w->parent, 0); break;
        case 1:
            for (window* s = sibling(w->parent, 0); s; s = sibling(w->parent, s->id)) result = s;
            break;
        case 2: result = sibling(w->parent, w->id); break;
        case 3:
            for (window* s = sibling(w->parent, 0); s != w; s = sibling(w->parent, s->id)) result = s;
            break;
        case 4: owner = w->owner; break;
        case 6: break;
        default: xp_set_error(WIN_INVALID_PARAMETER); break;
        }
    }
    uint32_t id = result ? result->id : owner;
    pthread_mutex_unlock(&lock);
    return id;
}

static uint32_t enum_windows(uint32_t root, uint32_t thread, uint32_t callback, uint32_t param) {
    if (!callback) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&lock);
    size_t count = 0;
    for (window* w = windows; w; w = w->next) ++count;
    uint32_t* ids = count ? malloc(count * sizeof *ids) : NULL;
    if (count && !ids) { pthread_mutex_unlock(&lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, 0); }
    size_t n = 0;
    for (window* w = windows; w; w = w->next) {
        int match = root == DESKTOP ? w->parent == DESKTOP : root ? is_child(root, w->id) :
                    w->thread == thread && w->parent == DESKTOP;
        if (match) ids[n++] = w->id;
    }
    pthread_mutex_unlock(&lock);
    uint32_t result = 1;
    for (size_t i = 0; i < n; ++i) {
        pthread_mutex_lock(&lock);
        int present = find_window(ids[i]) != NULL;
        pthread_mutex_unlock(&lock);
        uint32_t a[] = {ids[i], param};
        if (present && (!xp_callv(callback, &result, 2, a) || !result)) { result = 0; break; }
    }
    free(ids);
    return !!result;
}
FN(EnumChildWindows) { return enum_windows(A(0) ? A(0) : DESKTOP, 0, A(1), A(2)); }
FN(EnumThreadWindows) { return enum_windows(0, A(0), A(1), A(2)); }

FN(GetWindowThreadProcessId) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    uint32_t thread = w ? w->thread : 0;
    if (thread && P(1)) *(uint32_t*)P(1) = 1;
    pthread_mutex_unlock(&lock);
    return thread;
}

static uint32_t has_style(uint32_t id, uint32_t style, int invert, int parents) {
    pthread_mutex_lock(&lock);
    window* w = find_window(id);
    uint32_t result = id == DESKTOP ? style == WS_VISIBLE || invert : w != NULL;
    for (; w; w = parents ? find_window(w->parent) : NULL) {
        if (!!(w->style & style) == invert || (parents && w->parent == MESSAGE_ONLY)) {
            result = 0;
            break;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(IsWindow) { return has_style(A(0), 0, 1, 0); }
FN(IsWindowEnabled) { return has_style(A(0), WS_DISABLED, 1, 0); }
FN(IsWindowVisible) { return has_style(A(0), WS_VISIBLE, 0, 1); }
FN(IsIconic) { return has_style(A(0), WS_MINIMIZE, 0, 0); }
FN(IsZoomed) { return has_style(A(0), WS_MAXIMIZE, 0, 0); }

FN(EnableWindow) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    int old = w && (w->style & WS_DISABLED) != 0;
    int update = w && old == !!A(1);
    if (update) w->style ^= WS_DISABLED;
    pthread_mutex_unlock(&lock);
    if (update) send_message(A(0), WM_ENABLE, !!A(1), 0, 1);
    return old;
}

static uint32_t show_window(uint32_t id, uint32_t cmd) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    int old = w && (w->style & WS_VISIBLE) != 0;
    if (w) {
        if (!cmd) w->style &= ~WS_VISIBLE;
        else {
            w->style |= WS_VISIBLE;
            if (cmd == 2 || cmd == 6 || cmd == 7 || cmd == 11) w->style = (w->style & ~WS_MAXIMIZE) | WS_MINIMIZE;
            else if (cmd == 3) w->style = (w->style & ~WS_MINIMIZE) | WS_MAXIMIZE;
            else if (cmd == 1 || cmd == 9) w->style &= ~(WS_MINIMIZE | WS_MAXIMIZE);
            if (w->parent != MESSAGE_ONLY && !(w->style & WS_CHILD) && cmd != 4 && cmd != 7 && cmd != 8)
                foreground = id;
        }
    }
    int update = w && old != !!cmd;
    pthread_mutex_unlock(&lock);
    if (update) send_message(id, WM_SHOWWINDOW, !!cmd, 0, 1);
    return old;
}
FN(ShowWindow) { return show_window(A(0), A(1)); }

static point origin(window* w) {
    point pt = {0, 0};
    for (; w; w = find_window(w->parent)) {
        pt.x += (uint32_t)w->bounds.left;
        pt.y += (uint32_t)w->bounds.top;
    }
    return pt;
}

static rect client_rect(window* w) {
    return (rect){0, 0, (uint32_t)w->bounds.right - w->bounds.left, (uint32_t)w->bounds.bottom - w->bounds.top};
}

static uint32_t get_rect(uint32_t id, rect* out, int client) {
    if (!out) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (id == DESKTOP) { *out = screen; return 1; }
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    int result = w != NULL;
    if (w) {
        *out = client_rect(w);
        if (!client) {
            point pt = origin(w);
            out->left = pt.x; out->top = pt.y;
            out->right += (uint32_t)pt.x; out->bottom += (uint32_t)pt.y;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(GetClientRect) { return get_rect(A(0), P(1), 1); }
FN(GetWindowRect) { return get_rect(A(0), P(1), 0); }
int xp_window_rect(uint32_t id, int32_t out[4]) {
    rect r;
    if (!get_rect(id, &r, 0)) return 0;
    memcpy(out, &r, sizeof r);
    return 1;
}

static uint32_t map_points(uint32_t from, uint32_t to, point* pts, uint32_t count, int boolean) {
    if (!pts) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&lock);
    window* a = from && from != DESKTOP ? window_arg(from) : NULL;
    window* b = to && to != DESKTOP ? window_arg(to) : NULL;
    point one = origin(a), two = origin(b);
    pthread_mutex_unlock(&lock);
    if ((!a && from && from != DESKTOP) || (!b && to && to != DESKTOP)) return 0;
    uint32_t dx = (uint32_t)one.x - two.x, dy = (uint32_t)one.y - two.y;
    for (uint32_t i = 0; i < count; ++i) { pts[i].x += dx; pts[i].y += dy; }
    return boolean ? 1 : (uint16_t)dx | (dy << 16);
}
FN(ClientToScreen) { return map_points(A(0), 0, P(1), 1, 1); }
FN(ScreenToClient) { return map_points(0, A(0), P(1), 1, 1); }
FN(MapWindowPoints) { return map_points(A(0), A(1), P(2), A(3), 0); }

static uint32_t set_pos(uint32_t id, uint32_t after, uint32_t x, uint32_t y, uint32_t cx, uint32_t cy, uint32_t flags) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (!w) { pthread_mutex_unlock(&lock); return 0; }
    rect old = w->bounds, client = client_rect(w);
    if (flags & 2) { x = old.left; y = old.top; }
    if (flags & 1) { cx = client.right; cy = client.bottom; }
    w->bounds = (rect){x, y, x + cx, y + cy};
    if (!(flags & 4) && after != id) {
        window* sibling = find_window(after);
        if (after <= 1 || after >= UINT32_MAX - 1 || (sibling && sibling->parent == w->parent)) {
            window** link = &windows;
            while (*link != w) link = &(*link)->next;
            *link = w->next;
            link = sibling ? &sibling->next : &windows;
            if (after == 1) while (*link) link = &(*link)->next;
            w->next = *link;
            *link = w;
        }
    }
    pthread_mutex_unlock(&lock);
    if (flags & 0x80) show_window(id, 0);
    else if (flags & 0x40) show_window(id, (flags & 0x10) ? 4 : 5);
    if ((uint32_t)old.left != x || (uint32_t)old.top != y)
        send_message(id, WM_MOVE, 0, (uint16_t)x | (y << 16), 1);
    if ((uint32_t)client.right != cx || (uint32_t)client.bottom != cy)
        send_message(id, WM_SIZE, 0, (uint16_t)cx | (cy << 16), 1);
    return 1;
}
FN(SetWindowPos) { return set_pos(A(0), A(1), A(2), A(3), A(4), A(5), A(6)); }
FN(MoveWindow) { return set_pos(A(0), 0, A(1), A(2), A(3), A(4), 0x14); }

FN(GetWindowPlacement) {
    placement* p = P(1);
    if (!p || p->length != sizeof *p) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    if (w) {
        p->flags = w->placement_flags;
        p->show = w->style & WS_MINIMIZE ? 2 : w->style & WS_MAXIMIZE ? 3 : 1;
        p->min = w->min_pos; p->max = w->max_pos;
        p->normal = w->bounds;
    }
    pthread_mutex_unlock(&lock);
    return w != NULL;
}
FN(SetWindowPlacement) {
    const placement* p = P(1);
    if (!p || p->length != sizeof *p) return xp_error(WIN_INVALID_PARAMETER, 0);
    placement desired = *p;
    rect r = desired.normal;
    if (!set_pos(A(0), 0, r.left, r.top, (uint32_t)r.right - r.left, (uint32_t)r.bottom - r.top, 0x14)) return 0;
    pthread_mutex_lock(&lock);
    window* w = find_window(A(0));
    if (w) {
        w->placement_flags = desired.flags;
        w->min_pos = desired.min;
        w->max_pos = desired.max;
    }
    pthread_mutex_unlock(&lock);
    show_window(A(0), desired.show);
    return 1;
}

static uint32_t prop_access(uint32_t id, uint32_t name, uint32_t value, int action) {
    const uint16_t* text = name > UINT16_MAX ? copy_text(name, 0) : NULL;
    if (!name || (name > UINT16_MAX && !text)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t result = 0;
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    if (w) {
        property** link = &w->props;
        while (*link && (text ? (*link)->atom || !equal_name((*link)->name, text) : (*link)->atom != name))
            link = &(*link)->next;
        if (action == 1) {
            if (!*link) {
                size_t size = text ? (xp_wlen(text) + 1) * 2 : 0;
                *link = calloc(1, sizeof **link + size);
                if (*link) {
                    if (text) memcpy((*link)->name, text, size);
                    else (*link)->atom = name;
                }
            }
            if (*link) { (*link)->value = value; result = 1; }
            else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
        } else if (*link) {
            property* prop = *link;
            result = prop->value;
            if (action == -1) { *link = prop->next; free(prop); }
        }
    }
    pthread_mutex_unlock(&lock);
    free((void*)text);
    return result;
}
FN(GetPropA) { return prop_access(A(0), A(1), 0, 0); }
FN(SetPropA) { return prop_access(A(0), A(1), A(2), 1); }
FN(RemovePropA) { return prop_access(A(0), A(1), 0, -1); }

static uint32_t window_focus(uint32_t id, int set, int capture) {
    uint32_t thread = xp_thread_id();
    pthread_mutex_lock(&lock);
    queue* q = find_queue(thread, set);
    window* w = id ? window_arg(id) : NULL;
    int ok = set && q && (!id || (w && w->thread == thread && !(w->style & WS_DISABLED)));
    uint32_t* slot = !q ? NULL : capture ? &q->capture : &q->focus;
    uint32_t old = slot ? *slot : 0;
    if (ok) *slot = id;
    pthread_mutex_unlock(&lock);
    if (ok && old != id) {
        if (old) send_message(old, capture ? WM_CAPTURECHANGED : WM_KILLFOCUS, capture ? 0 : id, capture ? id : 0, 1);
        if (id && !capture) send_message(id, WM_SETFOCUS, old, 0, 1);
    }
    return set && !ok ? 0 : old;
}
FN(GetFocus) { return window_focus(0, 0, 0); }
FN(SetFocus) { return window_focus(A(0), 1, 0); }
FN(SetCapture) { return window_focus(A(0), 1, 1); }
FN(ReleaseCapture) { window_focus(0, 1, 1); return 1; }
FN(GetForegroundWindow) {
    pthread_mutex_lock(&lock);
    uint32_t result = foreground;
    pthread_mutex_unlock(&lock);
    return result;
}
FN(SetForegroundWindow) {
    pthread_mutex_lock(&lock);
    int ok = window_arg(A(0)) != NULL;
    if (ok) foreground = A(0);
    pthread_mutex_unlock(&lock);
    return ok;
}

FN(GetCursorPos) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&lock);
    *(point*)P(0) = cursor;
    pthread_mutex_unlock(&lock);
    return 1;
}
FN(SetCursorPos) {
    pthread_mutex_lock(&lock);
    cursor = (point){A(0), A(1)};
    pthread_mutex_unlock(&lock);
    return 1;
}

static uint32_t dlg_item(uint32_t id, uint32_t control) {
    pthread_mutex_lock(&lock);
    uint32_t result = 0;
    if (window_arg(id))
        for (window* w = sibling(id, 0); w; w = sibling(id, w->id))
            if (w->control == control) { result = w->id; break; }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(GetDlgItem) { return dlg_item(A(0), A(1)); }
FN(GetDlgCtrlID) { return window_long(A(0), -12, 0, 0, 1); }
FN(SendDlgItemMessageW) {
    uint32_t id = dlg_item(A(0), A(1));
    return id ? send_message(id, A(2), A(3), A(4), 1) : 0;
}
FN(GetDlgItemTextW) {
    uint32_t id = dlg_item(A(0), A(1));
    if (!id && P(2) && A(3)) *(uint16_t*)P(2) = 0;
    return id ? send_message(id, WM_GETTEXT, A(3), A(2), 1) : 0;
}
FN(SetDlgItemTextW) {
    uint32_t id = dlg_item(A(0), A(1));
    return id ? send_message(id, WM_SETTEXT, 0, A(2), 1) : 0;
}
FN(SetDlgItemInt) {
    char text[16];
    if (A(3)) snprintf(text, sizeof text, "%ld", (long)(int32_t)A(2));
    else snprintf(text, sizeof text, "%lu", (unsigned long)A(2));
    uint32_t id = dlg_item(A(0), A(1));
    return id ? send_message(id, WM_SETTEXT, 0, GUEST(text), 0) : 0;
}
FN(GetDlgItemInt) {
    char text[64] = {0};
    uint32_t id = dlg_item(A(0), A(1));
    if (id) send_message(id, WM_GETTEXT, sizeof text, GUEST(text), 0);
    char* start = text;
    while (*start == ' ') ++start;
    char* end;
    errno = 0;
    int64_t value = A(3) ? strtoll(start, &end, 10) : (int64_t)strtoull(start, &end, 10);
    int ok = start != end && !errno &&
             (A(3) ? value >= INT32_MIN && value <= INT32_MAX : *start != '-' && value >= 0 && value <= UINT32_MAX);
    if (P(2)) *(uint32_t*)P(2) = ok;
    return ok ? (uint32_t)value : 0;
}

static uint32_t scroll_access(uint32_t id, uint32_t bar, scroll_info* info, int set) {
    if (!info || bar > 2 || (info->size != 24 && info->size != 28)) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&lock);
    window* w = window_arg(id);
    uint32_t result = 0;
    if (w) {
        scroll_info* s = &w->scroll[bar];
        if (set) {
            if (info->mask & 1) { s->min = info->min; s->max = info->max >= info->min ? info->max : info->min; }
            if (info->mask & 2) s->page = info->page;
            if (info->mask & 4) s->pos = info->pos;
            uint64_t range = (int64_t)s->max - s->min + 1;
            if (s->page > range) s->page = range;
            int32_t max_pos = (int64_t)s->max - (s->page ? s->page - 1 : 0);
            if (s->pos > max_pos) s->pos = max_pos;
            if (s->pos < s->min) s->pos = s->min;
            result = s->pos;
        } else {
            if (info->mask & 1) { info->min = s->min; info->max = s->max; }
            if (info->mask & 2) info->page = s->page;
            if (info->mask & 4) info->pos = s->pos;
            if ((info->mask & 16) && info->size == 28) info->track = s->pos;
            result = 1;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(GetScrollInfo) { return scroll_access(A(0), A(1), P(2), 0); }
FN(SetScrollInfo) { return scroll_access(A(0), A(1), P(2), 1); }

FN(GetMenu) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    uint32_t menu = w && !(w->style & WS_CHILD) ? w->menu : 0;
    pthread_mutex_unlock(&lock);
    return menu;
}
FN(SetMenu) {
    xp_handle* menu = A(1) ? xp_handle_get(A(1), XP_MENU) : NULL;
    if (A(1) && !menu) return 0;
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    int ok = w && !(w->style & WS_CHILD);
    if (ok) w->menu = A(1);
    pthread_mutex_unlock(&lock);
    if (menu) xp_handle_put(menu);
    return ok;
}
FN(GetSystemMenu) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    uint32_t result = 0;
    if (w && A(1)) {
        if (w->system_menu) xp_destroy_menu(w->system_menu);
        w->system_menu = 0;
    } else if (w && (w->style & 0x80000)) {
        if (!w->system_menu) w->system_menu = xp_create_menu(1);
        result = w->system_menu;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

static void validate_rect(window* w, const rect* area) {
    if (!w->dirty) return;
    rect* pending = &w->invalid;
    if (!area) {
        w->dirty = w->erase = 0;
        return;
    }
    if (area->right <= area->left || area->bottom <= area->top ||
        area->right <= pending->left || area->left >= pending->right ||
        area->bottom <= pending->top || area->top >= pending->bottom) return;
    // Keep the bounding rectangle of the remaining paint work.
    if (area->left <= pending->left && area->right >= pending->right) {
        if (area->top <= pending->top) pending->top = area->bottom;
        else if (area->bottom >= pending->bottom) pending->bottom = area->top;
    } else if (area->top <= pending->top && area->bottom >= pending->bottom) {
        if (area->left <= pending->left) pending->left = area->right;
        else if (area->right >= pending->right) pending->right = area->left;
    }
    if (pending->right <= pending->left || pending->bottom <= pending->top)
        w->dirty = w->erase = 0;
}

static uint32_t invalidate(uint32_t id, const rect* invalid, int erase, int validate) {
    pthread_mutex_lock(&lock);
    window* w = id ? window_arg(id) : windows;
    int ok = !id || w;
    for (; w; w = id ? NULL : w->next) {
        if (validate) { validate_rect(w, invalid); continue; }
        rect r = client_rect(w);
        if (invalid) {
            if (invalid->left > r.left) r.left = invalid->left;
            if (invalid->top > r.top) r.top = invalid->top;
            if (invalid->right < r.right) r.right = invalid->right;
            if (invalid->bottom < r.bottom) r.bottom = invalid->bottom;
        }
        if (r.right <= r.left || r.bottom <= r.top) continue;
        if (!w->dirty) w->invalid = r;
        else {
            if (r.left < w->invalid.left) w->invalid.left = r.left;
            if (r.top < w->invalid.top) w->invalid.top = r.top;
            if (r.right > w->invalid.right) w->invalid.right = r.right;
            if (r.bottom > w->invalid.bottom) w->invalid.bottom = r.bottom;
        }
        w->dirty = 1;
        w->erase |= erase;
        find_queue(w->thread, 0)->changed |= QS_PAINT;
    }
    if (ok) pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return ok;
}
FN(InvalidateRect) { return invalidate(A(0), P(1), !!A(2), 0); }
FN(InvalidateRgn) { return A(1) ? xp_error(WIN_INVALID_HANDLE, 0) : invalidate(A(0), NULL, !!A(2), 0); }
FN(UpdateWindow) {
    pthread_mutex_lock(&lock);
    window* w = window_arg(A(0));
    int dirty = w && w->dirty;
    pthread_mutex_unlock(&lock);
    if (dirty) send_message(A(0), WM_PAINT, 0, 0, 1);
    return w != NULL;
}
FN(RedrawWindow) {
    if (A(2)) return xp_error(WIN_INVALID_HANDLE, 0);
    if ((A(3) & 1) && !invalidate(A(0), P(1), !!(A(3) & 4), 0)) return 0;
    if ((A(3) & 8) && !invalidate(A(0), P(1), 0, 1)) return 0;
    if ((A(3) & 0x100) && A(0)) return UpdateWindow(args, NULL);
    return 1;
}
FN(DrawMenuBar) { return IsWindow(args, NULL); }

FN(GetDC) {
    uint32_t id = A(0);
    return id && !IsWindow(args, NULL) ? xp_error(INVALID_WINDOW, 0) : xp_create_dc(id);
}
FN(ReleaseDC) { return xp_release_dc(A(1), A(0)); }
FN(BeginPaint) {
    if (!P(1)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t dc = GetDC(args, NULL);
    if (!dc) return 0;
    struct { uint32_t dc, erase; rect area; uint32_t reserved[10]; } paint = {.dc = dc};
    pthread_mutex_lock(&lock);
    window* w = find_window(A(0));
    int erase = w && w->dirty && w->erase;
    if (w && w->dirty) paint.area = w->invalid;
    if (w) w->dirty = w->erase = 0;
    pthread_mutex_unlock(&lock);
    if (erase) paint.erase = !send_message(A(0), WM_ERASEBKGND, dc, 0, 1);
    memcpy(P(1), &paint, sizeof paint);
    return dc;
}
FN(EndPaint) { return P(1) && xp_release_dc(*(uint32_t*)P(1), A(0)); }

static uint32_t post_message(uint32_t id, uint32_t thread, uint32_t msg, uint32_t wp, uint32_t lp) {
    uint32_t self = xp_thread_id();
    pthread_mutex_lock(&lock);
    window* w = id ? window_arg(id) : NULL;
    if (id && !w) { pthread_mutex_unlock(&lock); return 0; }
    if (w) thread = w->thread;
    if (!thread) thread = self;
    queue* q = find_queue(thread, !id && thread == self);
    if (!q || q->count == 10000) {
        pthread_mutex_unlock(&lock);
        return xp_error(q ? 1816 : thread == self ? WIN_NOT_ENOUGH_MEMORY : 1444, 0);
    }
    posted* m = malloc(sizeof *m);
    if (!m) { pthread_mutex_unlock(&lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, 0); }
    *m = (posted){NULL, {id, msg, wp, lp, ms_now(), cursor}};
    if (q->tail) q->tail->next = m;
    else q->head = m;
    q->tail = m;
    ++q->count;
    q->changed |= QS_POSTMESSAGE | QS_ALLPOSTMESSAGE;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return 1;
}
FN(PostMessageW) { return post_message(A(0), 0, A(1), A(2), A(3)); }
FN(PostThreadMessageA) { return A(0) ? post_message(0, A(0), A(1), A(2), A(3)) : xp_error(1444, 0); }
FN(PostQuitMessage) { post_message(0, 0, WM_QUIT, A(0), 0); return 0; }

FN(SetTimer) {
    uint32_t thread = xp_thread_id(), hwnd = A(0), id = A(1), period = A(2);
    if (period < 10) period = 10;
    if (period > INT32_MAX) period = INT32_MAX;
    pthread_mutex_lock(&lock);
    window* w = hwnd ? window_arg(hwnd) : NULL;
    if (hwnd && (!w || w->thread != thread)) {
        pthread_mutex_unlock(&lock);
        return xp_error(INVALID_WINDOW, 0);
    }
    queue* q = find_queue(thread, 1);
    timer* t = q ? q->timers : NULL;
    while (t && (t->hwnd != hwnd || t->id != id)) t = t->next;
    if (q && !t && (t = malloc(sizeof *t))) {
        if (!hwnd) {
            for (;;) {
                id = next_timer++;
                timer* other = q->timers;
                while (other && (other->hwnd || other->id != id)) other = other->next;
                if (id && !other) break;
            }
        }
        t->next = q->timers;
        q->timers = t;
    }
    int ok = t != NULL;
    if (t) {
        *t = (timer){t->next, hwnd, id, period, A(3), ms_now() + period, 0};
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&lock);
    return ok ? id ? id : 1 : xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
}
FN(KillTimer) {
    uint32_t thread = xp_thread_id();
    pthread_mutex_lock(&lock);
    queue* q = find_queue(thread, 0);
    timer** link = q ? &q->timers : NULL;
    if (link) while (*link && ((*link)->hwnd != A(0) || (*link)->id != A(1))) link = &(*link)->next;
    int ok = link && *link;
    if (ok) {
        timer* dead = *link;
        *link = dead->next;
        free(dead);
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static int matches(uint32_t window, uint32_t msg, uint32_t filter, uint32_t min, uint32_t max) {
    return msg == WM_QUIT || (((!min && !max) || (msg >= min && msg <= max)) &&
           (!filter || (filter == UINT32_MAX ? !window : filter == window || is_child(filter, window))));
}

static uint32_t timer_status(queue* q, uint64_t now, uint64_t* next) {
    uint32_t status = 0;
    for (timer* t = q->timers; t; t = t->next) {
        if (t->due <= now) {
            if (!t->announced) q->changed |= QS_TIMER;
            t->announced = 1;
            status = QS_TIMER;
        } else if (next && t->due < *next) *next = t->due;
    }
    return status;
}

static int take_message(queue* q, message* out, uint32_t filter, uint32_t min, uint32_t max,
                        uint32_t mask, int remove, uint64_t* deadline) {
    posted** link = &q->head, *prev = NULL;
    for (; *link; prev = *link, link = &(*link)->next) {
        posted* m = *link;
        if (!matches(m->msg.hwnd, m->msg.msg, filter, min, max)) continue;
        if (!(mask & QS_POSTMESSAGE) && m->msg.msg != WM_QUIT) continue;
        *out = m->msg;
        if (remove) {
            *link = m->next;
            if (q->tail == m) q->tail = prev;
            --q->count;
            free(m);
        }
        return 1;
    }
    uint64_t now = ms_now();
    if (mask & QS_PAINT) for (window* w = windows; w; w = w->next) {
        if (w->thread == q->thread && w->dirty && matches(w->id, WM_PAINT, filter, min, max)) {
            *out = (message){w->id, WM_PAINT, 0, 0, now, cursor};
            return 1;
        }
    }
    timer** next = NULL;
    if (mask & QS_TIMER) for (timer** t = &q->timers; *t; t = &(*t)->next) {
        if (!matches((*t)->hwnd, WM_TIMER, filter, min, max)) continue;
        if (!next || (*t)->due < (*next)->due) next = t;
    }
    if (!next) return 0;
    timer* t = *next;
    *deadline = t->due;
    if (t->due > now) return 0;
    *out = (message){t->hwnd, WM_TIMER, t->id, t->proc, now, cursor};
    if (remove) {
        t->due = now + t->period;
        t->announced = 0;
    }
    return 1;
}

static void wait_messages(uint64_t deadline) {
    if (deadline == UINT64_MAX) { pthread_cond_wait(&changed, &lock); return; }
    uint64_t now = ms_now();
    if (deadline <= now) return;
    uint64_t delay = deadline - now;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    uint32_t ns = until.tv_nsec + delay % 1000 * 1000000;
    until.tv_sec += delay / 1000 + ns / 1000000000;
    until.tv_nsec = ns % 1000000000;
    pthread_cond_timedwait(&changed, &lock, &until);
}

static uint32_t poll_message(uint32_t* args, int blocking) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, blocking ? UINT32_MAX : 0);
    uint32_t thread = xp_thread_id(), mask = blocking ? 0 : A(4) >> 16;
    if (!mask) mask = QS_POSTMESSAGE | QS_PAINT | QS_TIMER;
    pthread_mutex_lock(&lock);
    queue* q = find_queue(thread, 1);
    uint32_t result = 0;
    if (!q) result = xp_error(WIN_NOT_ENOUGH_MEMORY, blocking ? UINT32_MAX : 0);
    else for (;;) {
        if (A(1) && A(1) != UINT32_MAX && A(1) != DESKTOP && !find_window(A(1))) {
            result = xp_error(INVALID_WINDOW, blocking ? UINT32_MAX : 0);
            break;
        }
        pump_sent(q);
        message out;
        uint64_t deadline = UINT64_MAX;
        if (mask & QS_TIMER) timer_status(q, ms_now(), NULL);
        uint32_t inspected = mask | QS_SENDMESSAGE;
        if ((mask & QS_POSTMESSAGE) && !A(1) && !A(2) && !A(3)) inspected |= QS_ALLPOSTMESSAGE;
        q->changed &= ~inspected;
        if (take_message(q, &out, A(1), A(2), A(3), mask, blocking || (A(4) & 1), &deadline)) {
            memcpy(P(0), &out, sizeof out);
            result = !blocking || out.msg != WM_QUIT;
            break;
        }
        if (!blocking) break;
        wait_messages(deadline);
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(PeekMessageW) { return poll_message(args, 0); }
FN(GetMessageW) { return poll_message(args, 1); }
FN(DispatchMessageW) {
    const message* m = P(0);
    if (!m) return 0;
    if (m->msg == WM_TIMER && m->lp) {
        uint32_t a[] = {m->hwnd, WM_TIMER, m->wp, ms_now()};
        xp_callv(m->lp, NULL, 4, a);
        return 0;
    }
    return m->hwnd ? send_message(m->hwnd, m->msg, m->wp, m->lp, !user) : 0;
}
FN(DispatchMessageA) { return DispatchMessageW(args, (void*)1); }
FN(TranslateMessage) { return 0; } // No keyboard input is generated.
FN(GetMessageExtraInfo) { return 0; } // Posted and synthetic events carry no extra input info.

static uint32_t queue_status(queue* q, uint64_t now, uint64_t* next) {
    uint32_t status = (q->head ? QS_POSTMESSAGE | QS_ALLPOSTMESSAGE : 0) | (q->sends ? QS_SENDMESSAGE : 0);
    status |= timer_status(q, now, next);
    for (window* w = windows; w; w = w->next) if (w->thread == q->thread && w->dirty) { status |= QS_PAINT; break; }
    return status;
}
FN(GetQueueStatus) {
    uint32_t thread = xp_thread_id();
    pthread_mutex_lock(&lock);
    queue* q = find_queue(thread, 1);
    uint64_t next = UINT64_MAX;
    uint32_t result = 0;
    if (q) {
        uint32_t status = queue_status(q, ms_now(), &next);
        result = ((status & A(0)) << 16) | (q->changed & status & A(0));
        q->changed &= ~A(0);
    }
    pthread_mutex_unlock(&lock);
    return result;
}
FN(MsgWaitForMultipleObjects) {
    if (A(0) >= 64 || (A(0) && !P(1))) return xp_error(WIN_INVALID_PARAMETER, UINT32_MAX);
    uint32_t thread = xp_thread_id();
    uint64_t end = A(3) == UINT32_MAX ? UINT64_MAX : ms_now() + A(3);
    pthread_mutex_lock(&lock);
    queue* q = find_queue(thread, 1);
    if (!q) { pthread_mutex_unlock(&lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, UINT32_MAX); }
    uint32_t result;
    for (;;) {
        uint64_t now = ms_now(), next = end;
        uint32_t status = queue_status(q, now, &next);
        int ready = !!(status & q->changed & A(4));
        result = 258;
        if (A(0) && (!A(2) || ready)) result = xp_wait_for(A(0), P(1), !!A(2), 0);
        if (result != 258) break;
        if (ready && (!A(2) || !A(0))) { result = A(0); break; }
        if (now >= end) break;
        if (A(0) && next > now + 10) next = now + 10;
        wait_messages(next);
    }
    pthread_mutex_unlock(&lock);
    return result;
}

xp_win_api xp_user_api[] = {
    API(RegisterClassExA, 1), API(RegisterClassExW, 1), API(UnregisterClassA, 2), API(UnregisterClassW, 2),
    API(CreateWindowExA, 12), API(CreateWindowExW, 12), API(DestroyWindow, 1),
    API(DefWindowProcA, 4), API(DefWindowProcW, 4), API(CallWindowProcA, 5), API(CallWindowProcW, 5),
    API(GetClassInfoExW, 3), API(GetClassNameW, 3),
    API(GetDesktopWindow, 0), API(GetWindowLongA, 2), API(GetWindowLongW, 2), API(SetWindowLongA, 3), API(SetWindowLongW, 3),
    API(GetWindowTextW, 3), API(GetWindowTextLengthW, 1), API(SetWindowTextW, 2),
    API(IsChild, 2), API(GetParent, 1), API(SetParent, 2), API(FindWindowExW, 4), API(GetWindow, 2),
    API(EnumChildWindows, 3), API(EnumThreadWindows, 3), API(GetWindowThreadProcessId, 2), API(IsWindow, 1),
    API(IsWindowEnabled, 1), API(IsWindowVisible, 1), API(IsIconic, 1), API(IsZoomed, 1), API(EnableWindow, 2), API(ShowWindow, 2),
    API(GetClientRect, 2), API(GetWindowRect, 2), API(ClientToScreen, 2), API(ScreenToClient, 2), API(MapWindowPoints, 4),
    API(SetWindowPos, 7), API(MoveWindow, 6), API(GetWindowPlacement, 2), API(SetWindowPlacement, 2),
    API(GetPropA, 2), API(SetPropA, 3), API(RemovePropA, 2), API(GetFocus, 0), API(SetFocus, 1), API(SetCapture, 1),
    API(ReleaseCapture, 0), API(GetForegroundWindow, 0), API(SetForegroundWindow, 1), API(GetCursorPos, 1), API(SetCursorPos, 2),
    API(GetDlgItem, 2), API(GetDlgCtrlID, 1), API(SendDlgItemMessageW, 5), API(GetDlgItemTextW, 4), API(SetDlgItemTextW, 3),
    API(SetDlgItemInt, 4), API(GetDlgItemInt, 4), API(GetScrollInfo, 3), API(SetScrollInfo, 4),
    API(GetMenu, 1), API(SetMenu, 2), API(GetSystemMenu, 2), API(DrawMenuBar, 1),
    API(GetDC, 1), API(ReleaseDC, 2), API(BeginPaint, 2), API(EndPaint, 2), API(UpdateWindow, 1),
    API(InvalidateRect, 3), API(InvalidateRgn, 3), API(RedrawWindow, 4),
    API(SetTimer, 4), API(KillTimer, 2), API(SendMessageA, 4), API(SendMessageW, 4),
    API(PostMessageW, 4), ALIAS(PostMessageA, PostMessageW, 4),
    API(PostThreadMessageA, 4), ALIAS(PostThreadMessageW, PostThreadMessageA, 4), API(PostQuitMessage, 1),
    API(PeekMessageW, 5), ALIAS(PeekMessageA, PeekMessageW, 5), API(GetMessageW, 4), ALIAS(GetMessageA, GetMessageW, 4),
    API(DispatchMessageW, 1), API(DispatchMessageA, 1), API(TranslateMessage, 1),
    API(GetQueueStatus, 1), API(GetMessageExtraInfo, 0), API(MsgWaitForMultipleObjects, 5), END
};
