// User32 desktop objects and the headless Shell/CommDlg surfaces.
#include "xp_win32.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void free_handle(xp_handle* handle) { free(handle); }

typedef struct {
    uint32_t size, mask, type, state, id, submenu, checked, unchecked, data, text, chars, bitmap;
} menu_info;

typedef struct menu_item {
    struct menu_item* next;
    menu_info info;
    uint16_t* text;
} menu_item;

typedef struct {
    xp_handle handle;
    menu_item* items;
    uint32_t parent;
} menu;

static pthread_mutex_t menu_lock = PTHREAD_MUTEX_INITIALIZER;

static void free_menu(xp_handle* h) {
    menu* m = (menu*)h;
    while (m->items) {
        menu_item* item = m->items;
        m->items = item->next;
        free(item->text);
        free(item);
    }
    free(m);
}

uint32_t xp_create_menu(int system) {
    menu* m = calloc(1, sizeof *m);
    if (!m) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    if (system) {
        static const uint32_t ids[] = {0xf120, 0xf010, 0xf000, 0xf020, 0xf030, 0, 0xf060};
        static const char* names[] = {"Restore", "Move", "Size", "Minimize", "Maximize", "", "Close"};
        menu_item** link = &m->items;
        for (unsigned i = 0; i < sizeof ids / sizeof *ids; ++i) {
            menu_item* item = calloc(1, sizeof *item);
            if (!item || !(item->text = xp_widen(0, names[i], -1, NULL))) {
                free(item); free_menu(&m->handle);
                return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
            }
            item->info.id = ids[i];
            if (!ids[i]) item->info.type = 0x800; // MFT_SEPARATOR
            *link = item;
            link = &item->next;
        }
    }
    uint32_t id = xp_handle_new(&m->handle, XP_MENU, free_menu);
    if (!id) free_menu(&m->handle);
    return id;
}
FN(CreateMenu) { return xp_create_menu(0); }

static void menu_unparent(uint32_t id) {
    if (!id) return;
    menu* m = (menu*)xp_handle_get(id, XP_MENU);
    if (m) { m->parent = 0; xp_handle_put(&m->handle); }
}

static int destroy_menu(uint32_t id) {
    menu* m = (menu*)xp_handle_get(id, XP_MENU);
    if (!m) return 0;
    if (m->parent) {
        menu* parent = (menu*)xp_handle_get(m->parent, XP_MENU);
        if (parent) {
            for (menu_item* item = parent->items; item; item = item->next)
                if (item->info.submenu == id) item->info.submenu = 0;
            xp_handle_put(&parent->handle);
        }
    }
    for (menu_item* item = m->items; item; item = item->next) {
        uint32_t sub = item->info.submenu;
        if (sub) { item->info.submenu = 0; menu_unparent(sub); destroy_menu(sub); }
    }
    xp_handle_put(&m->handle);
    return xp_handle_close(id, XP_MENU);
}

int xp_destroy_menu(uint32_t id) {
    pthread_mutex_lock(&menu_lock);
    int ok = destroy_menu(id);
    pthread_mutex_unlock(&menu_lock);
    return ok;
}
FN(DestroyMenu) { return xp_destroy_menu(A(0)); }

static menu_item** menu_index(menu* m, uint32_t key, int position, uint32_t* owner) {
    menu_item** link = &m->items;
    if (position) {
        while (*link && key--) link = &(*link)->next;
    } else {
        while (*link && (*link)->info.id != key) {
            uint32_t sub = (*link)->info.submenu;
            if (sub) {
                menu* child = (menu*)xp_handle_get(sub, XP_MENU);
                if (child) {
                    uint32_t child_id = sub;
                    menu_item** found = menu_index(child, key, 0, &child_id);
                    xp_handle_put(&child->handle);
                    if (*found) { *owner = child_id; return found; }
                }
            }
            link = &(*link)->next;
        }
    }
    return link;
}

static uint32_t item_action(uint32_t id, uint32_t key, int position, menu_info* info, int action) {
    enum { GET, SET, INSERT, REMOVE, DELETE, ENABLE, ID };
    pthread_mutex_lock(&menu_lock);
    menu* m = (menu*)xp_handle_get(id, XP_MENU);
    uint32_t result = action == ENABLE || action == ID ? UINT32_MAX : 0;
    menu_item* item = NULL;
    if (!m) goto done;
    uint32_t owner = id;
    menu_item** link = menu_index(m, key, position, &owner);
    item = *link;
    if (action == INSERT) {
        item = calloc(1, sizeof *item);
        if (!item) { xp_set_error(WIN_NOT_ENOUGH_MEMORY); goto done; }
    } else if (!item) { xp_set_error(1456); goto done; }
    if (action == REMOVE || action == DELETE) {
        *link = item->next;
        menu_unparent(item->info.submenu);
        if (action == DELETE && item->info.submenu) destroy_menu(item->info.submenu);
        free(item->text);
        free(item);
        result = 1;
        goto done;
    }
    if (action == ID) {
        if (!item->info.submenu) result = item->info.id;
        goto done;
    }
    if (action == ENABLE) {
        result = item->info.state & 3;
        item->info.state = (item->info.state & ~3u) | (info->state & 3);
        goto done;
    }
    if (!info || (info->size != 44 && info->size != 48)) {
        xp_set_error(WIN_INVALID_PARAMETER);
        goto done;
    }
    menu_info* data = &item->info;
    uint32_t mask = info->mask;
    int legacy_string = (mask & 16) && !(data->type & (0x4 | 0x100 | 0x800));
    if (action == GET) {
        if (mask & (16 | 256)) info->type = data->type;
        if (mask & 1) info->state = data->state;
        if (mask & 2) info->id = data->id;
        if (mask & 4) info->submenu = data->submenu;
        if (mask & 8) { info->checked = data->checked; info->unchecked = data->unchecked; }
        if (mask & 32) info->data = data->data;
        if ((mask & 128) && info->size == 48) info->bitmap = data->bitmap;
        if ((mask & 64) || legacy_string) {
            uint32_t len = item->text ? xp_wlen(item->text) : 0;
            if (info->text && info->chars) {
                uint16_t* out = (void*)(uintptr_t)info->text;
                if (len >= info->chars) len = info->chars - 1;
                if (len) memcpy(out, item->text, len * 2);
                out[len] = 0;
            }
            info->chars = len;
        } else if ((mask & 16) && (data->type & 4)) info->text = data->bitmap;
        result = 1;
        goto done;
    }

    uint16_t* text = NULL;
    int replace_text = (mask & 64) || ((mask & 16) && !(info->type & (0x4 | 0x100 | 0x800)));
    if (replace_text && info->text) {
        const uint16_t* value = (const void*)(uintptr_t)info->text;
        size_t size = (xp_wlen(value) + 1) * 2;
        text = malloc(size);
        if (!text) { xp_set_error(WIN_NOT_ENOUGH_MEMORY); goto done; }
        memcpy(text, value, size);
    }
    if ((mask & 4) && info->submenu != data->submenu && info->submenu) {
        menu* child = (menu*)xp_handle_get(info->submenu, XP_MENU);
        uint32_t ancestor = owner;
        while (ancestor && ancestor != info->submenu) {
            menu* parent = (menu*)xp_handle_get(ancestor, XP_MENU);
            ancestor = parent ? parent->parent : 0;
            if (parent) xp_handle_put(&parent->handle);
        }
        int valid = child && !child->parent && !ancestor;
        if (valid) child->parent = owner;
        if (child) xp_handle_put(&child->handle);
        if (!valid) { free(text); xp_set_error(WIN_INVALID_PARAMETER); goto done; }
    }
    if (mask & (16 | 256)) data->type = info->type;
    if (mask & 1) data->state = info->state;
    if (mask & 2) data->id = info->id;
    if ((mask & 4) && data->submenu != info->submenu) { menu_unparent(data->submenu); data->submenu = info->submenu; }
    if (mask & 8) { data->checked = info->checked; data->unchecked = info->unchecked; }
    if (mask & 32) data->data = info->data;
    if ((mask & 128) && info->size == 48) data->bitmap = info->bitmap;
    if ((mask & 16) && (data->type & 4)) data->bitmap = info->text;
    if (replace_text) { free(item->text); item->text = text; }
    if (action == INSERT) { item->next = *link; *link = item; }
    result = 1;
done:
    if (action == INSERT && m && !result) free(item);
    if (m) xp_handle_put(&m->handle);
    pthread_mutex_unlock(&menu_lock);
    return result;
}
FN(GetMenuItemInfoW) { return item_action(A(0), A(1), !!A(2), P(3), 0); }
FN(SetMenuItemInfoW) { return item_action(A(0), A(1), !!A(2), P(3), 1); }
FN(InsertMenuItemW) { return item_action(A(0), A(1), !!A(2), P(3), 2); }
FN(RemoveMenu) { return item_action(A(0), A(1), A(2) & 0x400, NULL, 3); }
FN(DeleteMenu) { return item_action(A(0), A(1), A(2) & 0x400, NULL, 4); }
FN(EnableMenuItem) {
    menu_info info = {.state = A(2)};
    return item_action(A(0), A(1), A(2) & 0x400, &info, 5);
}
FN(GetMenuItemID) { return item_action(A(0), A(1), 1, NULL, 6); }

FN(GetMenuItemCount) {
    uint32_t count = 0;
    pthread_mutex_lock(&menu_lock);
    menu* m = (menu*)xp_handle_get(A(0), XP_MENU);
    if (m) {
        for (menu_item* item = m->items; item; item = item->next) ++count;
        xp_handle_put(&m->handle);
    } else count = UINT32_MAX;
    pthread_mutex_unlock(&menu_lock);
    return count;
}

typedef struct { xp_handle handle; uint32_t count; uint8_t data[]; } accelerators;
FN(CreateAcceleratorTableW) {
    if (!P(0) || !A(1) || A(1) > INT32_MAX / 6) return xp_error(WIN_INVALID_PARAMETER, 0);
    accelerators* a = malloc(sizeof *a + A(1) * 6);
    if (!a) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    a->handle = (xp_handle){0};
    a->count = A(1);
    memcpy(a->data, P(0), A(1) * 6);
    uint32_t id = xp_handle_new(&a->handle, XP_ACCEL, free_handle);
    if (!id) free(a);
    return id;
}
FN(DestroyAcceleratorTable) { return xp_handle_close(A(0), XP_ACCEL); }
FN(CopyAcceleratorTableW) {
    accelerators* a = (accelerators*)xp_handle_get(A(0), XP_ACCEL);
    if (!a) return 0;
    uint32_t count = a->count;
    if (P(1)) {
        if (count > A(2)) count = A(2);
        memcpy(P(1), a->data, count * 6);
    }
    xp_handle_put(&a->handle);
    return count;
}

typedef struct image {
    xp_handle handle;
    struct image* next;
    uint32_t id, key, size, shared, hot_x, hot_y, width, height;
    uint8_t data[];
} image;
static image* shared_images;
static pthread_mutex_t image_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t new_image(unsigned type, image info, const void* data) {
    pthread_mutex_lock(&image_lock);
    if (info.shared) {
        for (image* i = shared_images; i; i = i->next) {
            if (i->key == info.key && i->handle.type == type && i->size == info.size &&
                (!data || !memcmp(i->data, data, info.size))) {
                uint32_t id = i->id;
                pthread_mutex_unlock(&image_lock);
                return id;
            }
        }
    }
    image* i = info.size > SIZE_MAX - sizeof *i ? NULL : malloc(sizeof *i + info.size);
    uint32_t id = 0;
    if (i) {
        *i = info;
        i->handle = (xp_handle){0};
        if (info.size) memcpy(i->data, data, info.size);
        id = xp_handle_new(&i->handle, type, free_handle);
        if (id && info.shared) { i->id = id; i->next = shared_images; shared_images = i; }
        if (!id) free(i);
    } else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
    pthread_mutex_unlock(&image_lock);
    return id;
}

static uint32_t load_image(uint32_t module, uint32_t name, unsigned type, uint32_t flags) {
    if (type != XP_ICON && type != XP_CURSOR) return xp_error(WIN_NOT_SUPPORTED, 0);
    if (flags & 0x10) return xp_error(WIN_FILE_NOT_FOUND, 0); // LR_LOADFROMFILE
    int is_cursor = type == XP_CURSOR;
    if (!module && name >= 32512 && name <= 32767) {
        int stock = is_cursor ? (name <= 32516 || (name >= 32640 && name <= 32651) || name == 32671 || name == 32672) :
                    (name <= 32518 || name == 32525);
        if (!stock) return xp_error(1814, 0);
        return new_image(type, (image){.key = name, .shared = !!(flags & 0x8000), .width = 32, .height = 32}, NULL);
    }
    uint32_t size;
    const uint8_t* group = xp_resource(module, is_cursor ? 12 : 14, name, &size);
    if (!group) return 0;
    if (size < 20 || xp_u16(group) || xp_u16(group + 2) != (is_cursor ? 2 : 1) || !xp_u16(group + 4))
        return xp_error(1812, 0);
    uint32_t width = is_cursor ? xp_u16(group + 6) : group[6] ? group[6] : 256;
    uint32_t height = is_cursor ? xp_u16(group + 8) / 2 : group[7] ? group[7] : 256;
    const uint8_t* data = xp_resource(module, is_cursor ? 1 : 3, xp_u16(group + 18), &size);
    if (!data || size < (is_cursor ? 4u : 1u)) return 0;
    image info = {.key = GUEST(data), .size = size, .shared = !!(flags & 0x8000),
                  .width = width, .height = height};
    if (is_cursor) { info.hot_x = xp_u16(data); info.hot_y = xp_u16(data + 2); }
    return new_image(type, info, data);
}

FN(LoadCursorW) { return load_image(A(0), A(1), XP_CURSOR, 0x8000); }
FN(LoadIconW) { return load_image(A(0), A(1), XP_ICON, 0x8000); }
FN(LoadIconA) {
    uint16_t* name = A(1) > UINT16_MAX ? xp_widen(0, P(1), -1, NULL) : NULL;
    uint32_t id = A(1) > UINT16_MAX && !name ? 0 : load_image(A(0), name ? GUEST(name) : A(1), XP_ICON, 0x8000);
    free(name);
    return id;
}
FN(LoadImageW) {
    if (A(5) & 0x10) return xp_error(WIN_FILE_NOT_FOUND, 0);
    if (A(2) == 0) return xp_load_bitmap(A(0), A(1), A(5));
    if (A(2) != 1 && A(2) != 2) return xp_error(WIN_NOT_SUPPORTED, 0);
    return load_image(A(0), A(1), A(2) == 1 ? XP_ICON : XP_CURSOR, A(5));
}
FN(CreateIconIndirect) {
    const uint32_t* info = P(0);
    if (!info || !info[3]) return xp_error(WIN_INVALID_PARAMETER, 0);
    xp_handle* mask = xp_handle_get(info[3], XP_BITMAP);
    xp_handle* color = info[4] ? xp_handle_get(info[4], XP_BITMAP) : NULL;
    uint32_t id = 0;
    if (mask && (!info[4] || color))
        id = new_image(info[0] ? XP_ICON : XP_CURSOR, (image){.hot_x = info[1], .hot_y = info[2]}, NULL);
    if (mask) xp_handle_put(mask);
    if (color) xp_handle_put(color);
    return id;
}
static uint32_t destroy_image(uint32_t id, unsigned type) {
    image* i = (image*)xp_handle_get(id, type);
    if (!i) return 0;
    int shared = i->shared;
    xp_handle_put(&i->handle);
    return shared || xp_handle_close(id, type);
}
FN(DestroyIcon) { return destroy_image(A(0), XP_ICON); }
FN(DestroyCursor) { return destroy_image(A(0), XP_CURSOR); }
FN(DuplicateIcon) {
    image* i = (image*)xp_handle_get(A(1), XP_ICON);
    if (!i) return 0;
    image info = *i;
    info.shared = 0;
    uint32_t id = new_image(XP_ICON, info, i->data);
    xp_handle_put(&i->handle);
    return id;
}

FN(LoadStringW) {
    if (!P(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t size;
    const uint8_t* data = xp_resource(A(0), 6, ((A(1) & 0xffff) >> 4) + 1, &size);
    for (uint32_t i = 0; data && size >= 2; ++i) {
        uint32_t len = xp_u16(data);
        if (len > (size - 2) / 2) break;
        if (i == (A(1) & 15)) {
            if (!A(3)) *(uint32_t*)P(2) = GUEST(data + 2);
            else {
                if (len >= A(3)) len = A(3) - 1;
                memcpy(P(2), data + 2, len * 2);
                ((uint16_t*)P(2))[len] = 0;
            }
            return len;
        }
        data += 2 + len * 2;
        size -= 2 + len * 2;
    }
    if (A(3)) *(uint16_t*)P(2) = 0;
    else *(uint32_t*)P(2) = 0;
    return 0;
}

FN(CharUpperBuffW) { for (uint32_t i = 0; i < A(1); ++i) ((uint16_t*)P(0))[i] = xp_case(W(0)[i], 1); return A(1); }
FN(CharLowerBuffW) { for (uint32_t i = 0; i < A(1); ++i) ((uint16_t*)P(0))[i] = xp_case(W(0)[i], 0); return A(1); }
FN(CharUpperBuffA) { for (uint32_t i = 0; i < A(1); ++i) ((char*)P(0))[i] = toupper(((uint8_t*)P(0))[i]); return A(1); }
FN(CharLowerBuffA) { for (uint32_t i = 0; i < A(1); ++i) ((char*)P(0))[i] = tolower(((uint8_t*)P(0))[i]); return A(1); }
FN(CharNextW) { return A(0) + (W(0)[0] ? 2 : 0); }
FN(CharNextA) { return A(0) + (*(char*)P(0) ? 1 : 0); }

static uint32_t message_box(const char* text, uint32_t type) {
    static const uint8_t buttons[][4] = {{1}, {1, 2}, {3, 4, 5}, {6, 7, 2}, {6, 7}, {4, 2}, {2, 10, 11}};
    if (text) fprintf(stderr, "xp MessageBox: %s\n", text);
    uint32_t group = type & 15, index = (type >> 8) & 3;
    if (group >= sizeof buttons / sizeof *buttons) return xp_error(WIN_INVALID_PARAMETER, 0);
    return buttons[group][index] ? buttons[group][index] : buttons[group][0];
}
FN(MessageBoxA) { return message_box(P(1), A(3)); }
FN(MessageBoxW) {
    char* text = P(1) ? xp_utf8(W(1)) : NULL;
    uint32_t result = message_box(text, A(3));
    free(text);
    return result;
}

FN(DialogBoxParamW) {
    uint32_t size;
    return xp_resource(A(0), 5, A(1), &size) ? 2 : UINT32_MAX;
}
FN(DialogBoxIndirectParamW) { return P(1) ? 2 : xp_error(WIN_INVALID_PARAMETER, UINT32_MAX); }
FN(CreateDialogParamW) {
    uint32_t size;
    if (!xp_resource(A(0), 5, A(1), &size)) return 0;
    return xp_error(1223, 0); // ERROR_CANCELLED
}
FN(CreateDialogIndirectParamW) { return xp_error(P(1) ? 1223 : WIN_INVALID_PARAMETER, 0); }
FN(EndDialog) { return xp_error(1400, 0); }
FN(IsDialogMessageW) { return 0; }
FN(TrackPopupMenuEx) { return 0; }

FN(GetDialogBaseUnits) { return 8 | (16 << 16); }
FN(MapDialogRect) {
    return xp_error(P(1) && A(0) ? 1400 : WIN_INVALID_PARAMETER, 0);
}

enum { MONITOR = 0x81 };
typedef struct { int32_t l, t, r, b; } desktop_rect;
static const desktop_rect screen = {0, 0, 960, 544};

static int on_monitor(const desktop_rect* r) {
    return r && r->l < screen.r && r->r > 0 && r->t < screen.b && r->b > 0;
}
FN(GetMonitorInfoW) {
    uint32_t* ptr = P(1);
    if (A(0) != MONITOR || !ptr || (ptr[0] != 40 && ptr[0] != 104)) return xp_error(WIN_INVALID_PARAMETER, 0);
    memcpy(ptr + 1, &screen, sizeof screen);
    memcpy(ptr + 5, &screen, sizeof screen);
    ptr[9] = 1;
    if (ptr[0] == 104) {
        memset(ptr + 10, 0, 64);
        xp_to_wide(0, 0, "\\\\.\\DISPLAY1", -1, (uint16_t*)(ptr + 10), 32);
    }
    return 1;
}
FN(MonitorFromPoint) {
    return A(2) || (A(0) < (uint32_t)screen.r && A(1) < (uint32_t)screen.b) ? MONITOR : 0;
}
FN(MonitorFromRect) { return A(1) || on_monitor(P(0)) ? MONITOR : 0; }
FN(MonitorFromWindow) {
    int32_t r[4];
    if (A(1) || (xp_window_rect(A(0), r) && on_monitor(&(desktop_rect){r[0], r[1], r[2], r[3]}))) return MONITOR;
    return 0;
}
FN(EnumDisplayMonitors) {
    if (!A(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    desktop_rect clip = screen;
    if (P(1)) {
        const desktop_rect* r = P(1);
        if (!on_monitor(r)) return 1;
        if (r->l > clip.l) clip.l = r->l;
        if (r->t > clip.t) clip.t = r->t;
        if (r->r < clip.r) clip.r = r->r;
        if (r->b < clip.b) clip.b = r->b;
    }
    uint32_t a[] = {MONITOR, A(0), GUEST(&clip), A(3)}, result = 0;
    return xp_callv(A(2), &result, 4, a) && result;
}
FN(GetSystemMetrics) {
    switch (A(0)) {
    case 0: case 16: case 59: case 61: case 78: return screen.r;
    case 1: case 17: case 60: case 62: case 79: return screen.b;
    case 2: case 3: case 4: case 15: case 20: case 21: return 17;
    case 5: case 6: return 1;
    case 7: case 8: return 3;
    case 9: case 10: case 18: case 19: case 49: case 50: return 16;
    case 11: case 12: case 13: case 14: return 32;
    case 32: case 33: return 4;
    case 36: case 37: case 68: case 69: return 4;
    case 43: return 3;
    case 80: return 1;
    default: return 0;
    }
}
FN(GetSysColor) {
    static const uint32_t colors[] = {
        0xc8c8c8, 0, 0xd1b499, 0xdbcdbf, 0xf0f0f0, 0xffffff, 0x646464, 0, 0, 0,
        0xb4b4b4, 0xf4f7fc, 0xababab, 0xff9933, 0xffffff, 0xf0f0f0, 0xa0a0a0, 0x6d6d6d, 0,
        0x434e54, 0xffffff, 0x696969, 0xe3e3e3, 0, 0xe1ffff, 0, 0xcc6600, 0xead1b9, 0xf2e4d7,
        0xff9933, 0xf0f0f0
    };
    return A(0) < sizeof colors / sizeof *colors ? colors[A(0)] : 0;
}
FN(GetDoubleClickTime) { return 500; }
FN(GetKeyNameTextW) { if (P(1) && A(2)) *(uint16_t*)P(1) = 0; return 0; }
FN(MapVirtualKeyW) { return 0; }
FN(ChangeDisplaySettingsA) { return A(0) ? (uint32_t)-2 : 0; } // DISP_CHANGE_BADMODE
FN(LockWindowUpdate) { return A(0) ? xp_error(WIN_NOT_SUPPORTED, 0) : 1; }
FN(RegisterHotKey) { return xp_error(1409, 0); }
FN(UnregisterHotKey) { return xp_error(1419, 0); }
FN(RegisterDeviceNotificationW) { return xp_error(WIN_NOT_SUPPORTED, 0); }
FN(UnregisterDeviceNotification) { return xp_error(WIN_INVALID_HANDLE, 0); }

typedef struct window_message_name {
    struct window_message_name* next;
    uint32_t id;
    uint16_t name[];
} window_message_name;

static pthread_mutex_t name_lock = PTHREAD_MUTEX_INITIALIZER;
static window_message_name* names;
static unsigned next_msg = 0xc000;
FN(RegisterWindowMessageW) {
    if (!W(0) || !W(0)[0]) return xp_error(WIN_INVALID_PARAMETER, 0);
    size_t size = (xp_wlen(W(0)) + 1) * 2;
    pthread_mutex_lock(&name_lock);
    window_message_name* n = names;
    for (; n; n = n->next) {
        const uint16_t *a = n->name, *b = W(0);
        while (*a && xp_case(*a, 1) == xp_case(*b, 1)) { ++a; ++b; }
        if (xp_case(*a, 1) == xp_case(*b, 1)) break;
    }
    if (!n && next_msg <= UINT16_MAX && (n = malloc(sizeof *n + size))) {
        memcpy(n->name, W(0), size);
        n->id = next_msg++;
        n->next = names;
        names = n;
    }
    uint32_t id = n ? n->id : 0;
    pthread_mutex_unlock(&name_lock);
    return id ? id : xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
}
FN(RegisterWindowMessageA) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint16_t* name = xp_widen(0, P(0), -1, NULL);
    uint32_t a[] = {GUEST(name)}, id = name ? RegisterWindowMessageW(a, NULL) : 0;
    free(name);
    return id;
}

xp_win_api xp_user_desktop_api[] = {
    ALIAS(FillRect, xp_fill_rect, 3),
    API(CharUpperBuffA, 2), API(CharUpperBuffW, 2), API(CharLowerBuffA, 2), API(CharLowerBuffW, 2),
    API(CharNextA, 1), API(CharNextW, 1), API(MessageBoxA, 4), API(MessageBoxW, 4),
    API(CreateMenu, 0), ALIAS(CreatePopupMenu, CreateMenu, 0), API(DestroyMenu, 1), API(GetMenuItemCount, 1),
    API(GetMenuItemID, 2), API(GetMenuItemInfoW, 4), API(SetMenuItemInfoW, 4), API(InsertMenuItemW, 4),
    API(DeleteMenu, 3), API(RemoveMenu, 3), API(EnableMenuItem, 3), API(TrackPopupMenuEx, 6),
    API(CreateAcceleratorTableW, 2), API(DestroyAcceleratorTable, 1), API(CopyAcceleratorTableW, 3),
    API(CreateIconIndirect, 1), API(DestroyIcon, 1), API(DestroyCursor, 1),
    API(LoadCursorW, 2), API(LoadIconA, 2), API(LoadIconW, 2), API(LoadImageW, 6), API(LoadStringW, 4),
    API(DialogBoxParamW, 5), API(DialogBoxIndirectParamW, 5), API(CreateDialogParamW, 5),
    API(CreateDialogIndirectParamW, 5), API(EndDialog, 2), API(IsDialogMessageW, 2),
    API(GetDialogBaseUnits, 0), API(MapDialogRect, 2), API(GetMonitorInfoW, 2), API(MonitorFromPoint, 3),
    API(MonitorFromRect, 2), API(MonitorFromWindow, 2), API(EnumDisplayMonitors, 4),
    API(GetSystemMetrics, 1), API(GetSysColor, 1), API(GetDoubleClickTime, 0), API(GetKeyNameTextW, 3),
    API(MapVirtualKeyW, 2), API(ChangeDisplaySettingsA, 2), API(LockWindowUpdate, 1),
    API(RegisterHotKey, 4), API(UnregisterHotKey, 2), API(RegisterDeviceNotificationW, 3),
    API(UnregisterDeviceNotification, 1), API(RegisterWindowMessageA, 1), API(RegisterWindowMessageW, 1), END
};

FN(ExtractIconW) { return 0; }
FN(SHBrowseForFolderW) { return 0; }
FN(SHGetDesktopFolder) {
    if (!P(0)) return 0x80070057;
    *(uint32_t*)P(0) = 0;
    return 0x80004005;
}
FN(SHGetFileInfoW) {
    if (P(2)) memset(P(2), 0, A(3) < 692 ? A(3) : 692);
    return 0;
}
FN(SHGetMalloc) { return SHGetDesktopFolder(args, NULL); }
FN(SHGetPathFromIDListW) { if (P(1)) *(uint16_t*)P(1) = 0; return 0; }
FN(ShellExecuteExW) {
    uint32_t* info = P(0);
    if (!info || info[0] != 60) return xp_error(WIN_INVALID_PARAMETER, 0);
    info[8] = 5; // SE_ERR_ACCESSDENIED
    if (info[1] & 0x40) info[14] = 0; // SEE_MASK_NOCLOSEPROCESS
    return xp_error(WIN_ACCESS_DENIED, 0);
}

xp_win_api xp_shell_api[] = {
    API(DuplicateIcon, 2), API(ExtractIconW, 3), API(SHBrowseForFolderW, 1), API(SHGetDesktopFolder, 1),
    API(SHGetFileInfoW, 5), API(SHGetMalloc, 1), API(SHGetPathFromIDListW, 2), API(ShellExecuteExW, 1), END
};

FN(CommDlgExtendedError) { return 0; }
FN(GetOpenFileNameW) { return 0; }
xp_win_api xp_dialog_api[] = {
    API(CommDlgExtendedError, 0), API(GetOpenFileNameW, 1), ALIAS(GetSaveFileNameW, GetOpenFileNameW, 1), END
};

typedef struct mm_timer {
    struct mm_timer* next;
    uint64_t due;
    uint32_t id, delay, callback, context, flags;
    int running, cancelled;
} mm_timer;

static pthread_mutex_t mm_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mm_changed = PTHREAD_COND_INITIALIZER;
static pthread_t mm_thread;
static mm_timer* mm_timers;
static uint32_t next_mm_id;
static int mm_running;

static uint64_t mm_now(void) { return xp_ticks() / 1000000; }

static void* run_mm_timers(void* unused) {
    (void)unused;
    int attached = xp_dll_thread_notify(2);
    pthread_mutex_lock(&mm_lock);
    for (;;) {
        mm_timer* next = NULL;
        mm_timer** link = &mm_timers;
        while (*link) {
            mm_timer* t = *link;
            if (!attached || t->cancelled) {
                *link = t->next;
                free(t);
                continue;
            }
            if (!next || t->due < next->due) next = t;
            link = &t->next;
        }
        if (!next) break;
        uint64_t now = mm_now();
        if (now < next->due) {
            uint64_t delay = next->due - now;
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            uint32_t ns = until.tv_nsec + delay % 1000 * 1000000;
            until.tv_sec += delay / 1000 + ns / 1000000000;
            until.tv_nsec = ns % 1000000000;
            pthread_cond_timedwait(&mm_changed, &mm_lock, &until);
            continue;
        }
        next->running = 1;
        pthread_mutex_unlock(&mm_lock);
        int ok;
        if (next->flags & 0x10) {
            uint32_t proc = xp_system_proc(xp_system_module("kernel32"), "SetEvent");
            ok = xp_callv(proc, NULL, 1, &next->callback);
        } else {
            uint32_t a[] = {next->id, 0, next->context, 0, 0};
            ok = xp_callv(next->callback, NULL, 5, a);
        }
        pthread_mutex_lock(&mm_lock);
        next->running = 0;
        if (!ok || !(next->flags & 1)) next->cancelled = 1;
        else next->due = mm_now() + next->delay;
        pthread_cond_broadcast(&mm_changed);
    }
    mm_running = 0;
    pthread_mutex_unlock(&mm_lock);
    xp_fls_cleanup();
    xp_dll_thread_notify(3);
    return NULL;
}

FN(timeGetTime) { return (uint32_t)mm_now(); }
FN(timeBeginPeriod) { return A(0) && A(0) <= 1000 ? 0 : 97; }
FN(timeSetEvent) {
    if (!A(0) || A(0) > 1000 || !A(2) || (A(4) & ~(0x100 | 0x10 | 1))) return 0;
    mm_timer* t = calloc(1, sizeof *t);
    if (!t) return 0;
    pthread_mutex_lock(&mm_lock);
    if (!mm_running) {
        if (pthread_create(&mm_thread, NULL, run_mm_timers, NULL)) {
            pthread_mutex_unlock(&mm_lock);
            free(t);
            return 0;
        }
        pthread_detach(mm_thread);
        mm_running = 1;
    }
    if (!++next_mm_id) ++next_mm_id;
    *t = (mm_timer){.next = mm_timers, .due = mm_now() + A(0), .id = next_mm_id, .delay = A(0),
                    .callback = A(2), .context = A(3), .flags = A(4)};
    mm_timers = t;
    uint32_t id = t->id;
    pthread_cond_broadcast(&mm_changed);
    pthread_mutex_unlock(&mm_lock);
    return id;
}

static mm_timer* find_mm_timer(uint32_t id) {
    for (mm_timer* t = mm_timers; t; t = t->next) if (t->id == id) return t;
    return NULL;
}

FN(timeKillEvent) {
    pthread_mutex_lock(&mm_lock);
    mm_timer* t = find_mm_timer(A(0));
    uint32_t result = 97;
    if (t && !t->cancelled) {
        t->cancelled = 1;
        result = 0;
        if ((t->flags & 0x100) && !pthread_equal(pthread_self(), mm_thread))
            while ((t = find_mm_timer(A(0))) && t->running) pthread_cond_wait(&mm_changed, &mm_lock);
        pthread_cond_broadcast(&mm_changed);
    }
    pthread_mutex_unlock(&mm_lock);
    return result;
}

xp_win_api xp_winmm_api[] = {
    API(timeGetTime, 0), API(timeBeginPeriod, 1), ALIAS(timeEndPeriod, timeBeginPeriod, 1),
    API(timeSetEvent, 5), API(timeKillEvent, 1), END
};
