// Synchronous Win32 file and directory operations backed by host descriptors.
#ifndef __vita__
#define _FILE_OFFSET_BITS 64
#endif
#include "xp_win32.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { INVALID = UINT32_MAX, FILE_DIR = 0x10, FILE_NORMAL = 0x80 };
static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER;
static char* current_dir;

static char* xp_path(const char* name, uint32_t cp) {
    if (!name || !*name) { xp_set_error(WIN_INVALID_PARAMETER); return NULL; }
    uint16_t* wide = xp_widen(cp, name, -1, NULL);
    char* text = wide ? xp_utf8(wide) : NULL;
    free(wide);
    if (!text) return NULL;
    for (char* p = text; *p; ++p) if (*p == '\\') *p = '/';
    if (!strncmp(text, "//?/", 4)) memmove(text, text + 4, strlen(text + 4) + 1);
    if ((text[0] == 'C' || text[0] == 'c') && text[1] == ':' && text[2] == '/')
        memmove(text, text + 2, strlen(text + 2) + 1);
    return text;
}

char* xp_file_path(const void* name, int wide) {
    char* in = wide && name ? xp_utf8(name) : NULL;
    char* path = wide && !in ? NULL : xp_path(wide ? in : name, wide ? 65001 : 0);
    free(in);
    if (wide && !name) xp_set_error(WIN_INVALID_PARAMETER);
    if (!path || path[0] == '/' || strchr(path, ':')) return path;
    pthread_mutex_lock(&files_lock);
    if (current_dir) {
        size_t size = strlen(current_dir) + strlen(path) + 2;
        char* full = malloc(size);
        if (full) snprintf(full, size, "%s/%s", current_dir, path);
        else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
        free(path);
        path = full;
    }
    pthread_mutex_unlock(&files_lock);
    return path;
}

static uint32_t file_err(uint32_t value) { return xp_error(xp_errno(errno), value); }

typedef struct file {
    xp_handle handle;
    struct file* next;
    int fd, remove;
    uint32_t access, share;
    dev_t device;
    ino_t inode;
    char* path;
} file;

static file* opened;
static int same_file(const file* f, const struct stat* st, const char* path) {
    return f->device == st->st_dev && f->inode == st->st_ino &&
           (st->st_ino || (f->path && !strcmp(path, f->path)));
}

static void destroy_file(xp_handle* h) {
    file* f = (file*)h;
    pthread_mutex_lock(&files_lock);
    file** link = &opened;
    while (*link && *link != f) link = &(*link)->next;
    if (*link) *link = f->next;
    close(f->fd);
    if (f->remove) unlink(f->path);
    pthread_mutex_unlock(&files_lock);
    free(f->path);
    free(f);
}

static uint32_t create_file(uint32_t* args, int wide) {
    uint32_t desired = A(1), share = A(2), creation = A(4), attrs = A(5);
    if (creation < 1 || creation > 5 || share & ~7u || attrs & 0x40000000)
        return xp_error(WIN_INVALID_PARAMETER, INVALID);
    uint32_t access = ((desired & 0xa0000000) ? 1 : 0) | ((desired & 0x40000000) ? 2 : 0) |
                      ((desired & 0x10000 || attrs & 0x04000000) ? 4 : 0);
    if (!(access & 2) && creation == 5) return xp_error(WIN_ACCESS_DENIED, INVALID);
    char* path = xp_file_path(P(0), wide);
    if (!path) return INVALID;
    int mode = (access & 2) ? (access & 1) ? O_RDWR : O_WRONLY : O_RDONLY;
    uint32_t error = 0;
    struct stat st;
    pthread_mutex_lock(&files_lock);
    int existed = !stat(path, &st);
    if (existed) {
        for (file* f = opened; f; f = f->next) {
            if (same_file(f, &st, path) &&
                ((access & ~f->share) || (f->access & ~share))) {
                error = WIN_SHARING_VIOLATION;
                break;
            }
        }
        if (S_ISDIR(st.st_mode) && !(attrs & 0x02000000)) error = WIN_ACCESS_DENIED;
    }
    if (error) goto fail;
    if (creation <= 2 || creation == 4) mode |= O_CREAT;
    if (creation == 1) mode |= O_EXCL;
    if (creation == 2 || creation == 5) mode |= O_TRUNC;
    int fd = open(path, mode, attrs & 1 ? 0444 : 0666);
    if (fd < 0) {
        error = errno == EEXIST ? WIN_FILE_EXISTS : xp_errno(errno);
        goto fail;
    }
    file* f = calloc(1, sizeof *f);
    if (!f) { close(fd); error = WIN_NOT_ENOUGH_MEMORY; goto fail; }
    if (!fstat(fd, &st)) { f->device = st.st_dev; f->inode = st.st_ino; }
    f->fd = fd; f->access = access; f->share = share; f->path = path; f->remove = !!(attrs & 0x04000000);
    uint32_t id = xp_handle_new(&f->handle, XP_FILE, destroy_file);
    if (!id) { close(fd); free(f); error = WIN_NOT_ENOUGH_MEMORY; goto fail; }
    f->next = opened; opened = f;
    pthread_mutex_unlock(&files_lock);
    if (creation == 2 || creation == 4) xp_set_error(existed ? WIN_ALREADY_EXISTS : 0);
    return id;
fail:
    pthread_mutex_unlock(&files_lock);
    free(path);
    return xp_error(error, INVALID);
}

FN(CreateFileA) { return create_file(args, 0); }
FN(CreateFileW) { return create_file(args, 1); }

static file* get_file(uint32_t id) { return (file*)xp_handle_get(id, XP_FILE); }

static uint32_t file_io(uint32_t* args, int writing) {
    if (P(3)) *(uint32_t*)P(3) = 0;
    if (P(4)) return xp_error(WIN_NOT_SUPPORTED, 0);
    if (!P(3) || (A(2) && !P(1)) || A(2) > INT32_MAX) return xp_error(WIN_INVALID_PARAMETER, 0);
    file* f = get_file(A(0));
    if (!f) return 0;
    uint32_t error = 0;
    ssize_t n = 0;
    if (!(f->access & (writing ? 2 : 1))) error = WIN_ACCESS_DENIED;
    else {
        do { n = writing ? write(f->fd, P(1), A(2)) : read(f->fd, P(1), A(2)); } while (n < 0 && errno == EINTR);
        if (n < 0) error = xp_errno(errno);
    }
    xp_handle_put(&f->handle);
    if (error) return xp_error(error, 0);
    *(uint32_t*)P(3) = n;
    return 1;
}
FN(ReadFile) { return file_io(args, 0); }
FN(WriteFile) { return file_io(args, 1); }
FN(FlushFileBuffers) {
    file* f = get_file(A(0));
    if (!f) return 0;
    uint32_t ret = !fsync(f->fd) ? 1 : file_err(0);
    xp_handle_put(&f->handle);
    return ret;
}

static uint64_t seek_file(uint32_t id, int64_t delta, uint32_t from) {
    if (from > 2 || (off_t)delta != delta) { xp_set_error(WIN_INVALID_PARAMETER); return UINT64_MAX; }
    file* f = get_file(id);
    if (!f) return UINT64_MAX;
    off_t pos = lseek(f->fd, delta, from == 0 ? SEEK_SET : from == 1 ? SEEK_CUR : SEEK_END);
    if (pos < 0) xp_set_error(errno == EINVAL ? WIN_NEGATIVE_SEEK : xp_errno(errno));
    xp_handle_put(&f->handle);
    return pos;
}
FN(SetFilePointer) {
    int64_t offset = P(2) ? (int64_t)((uint64_t)*(uint32_t*)P(2) << 32 | A(1)) : (int32_t)A(1);
    uint64_t result = seek_file(A(0), offset, A(3));
    if (result == UINT64_MAX) return INVALID;
    if (P(2)) *(uint32_t*)P(2) = result >> 32;
    if ((uint32_t)result == INVALID) xp_set_error(0);
    return (uint32_t)result;
}
FN(SetFilePointerEx) {
    uint64_t pos = seek_file(A(0), A(1) | (uint64_t)A(2) << 32, A(4));
    if (pos == UINT64_MAX) return 0;
    if (P(3)) memcpy(P(3), &pos, 8);
    return 1;
}
FN(SetEndOfFile) {
    file* f = get_file(A(0));
    if (!f) return 0;
    off_t pos = lseek(f->fd, 0, SEEK_CUR);
    uint32_t ret = pos >= 0 && !ftruncate(f->fd, pos) ? 1 : file_err(0);
    xp_handle_put(&f->handle);
    return ret;
}

static int file_stat(uint32_t id, struct stat* st) {
    file* f = get_file(id);
    if (!f) return 0;
    int ok = !fstat(f->fd, st);
    if (!ok) file_err(0);
    xp_handle_put(&f->handle);
    return ok;
}

FN(GetFileSize) {
    struct stat st;
    if (!file_stat(A(0), &st)) return INVALID;
    uint64_t size = st.st_size;
    if (P(1)) *(uint32_t*)P(1) = size >> 32;
    if ((uint32_t)size == INVALID) xp_set_error(0);
    return (uint32_t)size;
}
FN(GetFileSizeEx) {
    struct stat st;
    if (!P(1)) return xp_error(WIN_INVALID_PARAMETER, 0);
    if (!file_stat(A(0), &st)) return 0;
    uint64_t size = st.st_size;
    memcpy(P(1), &size, 8);
    return 1;
}
FN(GetFileType) {
    struct stat st;
    if (!file_stat(A(0), &st)) return 0;
    return S_ISCHR(st.st_mode) ? 2 : S_ISFIFO(st.st_mode) ? 3 : 1;
}

static uint64_t filetime(time_t unix_time) { return (unix_time + INT64_C(11644473600)) * 10000000; }
static void put_time(void* dst, time_t time) { uint64_t ticks = filetime(time); if (dst) memcpy(dst, &ticks, 8); }
FN(GetFileTime) {
    struct stat st;
    if (!file_stat(A(0), &st)) return 0;
    put_time(P(1), st.st_ctime); put_time(P(2), st.st_atime); put_time(P(3), st.st_mtime);
    return 1;
}
static uint32_t attributes(const struct stat* st) {
    uint32_t flags = S_ISDIR(st->st_mode) ? FILE_DIR : 0;
    if (!(st->st_mode & 0222)) flags |= 1;
    return flags ? flags : FILE_NORMAL;
}
static void stat_data(void* p, const struct stat* st) {
    uint32_t* out = p;
    out[0] = attributes(st);
    put_time(out + 1, st->st_ctime); put_time(out + 3, st->st_atime); put_time(out + 5, st->st_mtime);
    out[7] = (uint64_t)st->st_size >> 32; out[8] = st->st_size;
}
static uint32_t file_attrs(uint32_t* args, int wide, int extended) {
    if (extended && (A(1) || !P(2))) return xp_error(WIN_INVALID_PARAMETER, 0);
    char* path = xp_file_path(P(0), wide);
    uint32_t result = extended ? 0 : INVALID;
    if (!path) return result;
    struct stat st;
    if (stat(path, &st)) file_err(0);
    else if (!extended) result = attributes(&st);
    else { stat_data(P(2), &st); result = 1; }
    free(path);
    return result;
}
FN(GetFileAttributesA) { return file_attrs(args, 0, 0); }
FN(GetFileAttributesW) { return file_attrs(args, 1, 0); }
FN(GetFileAttributesExA) { return file_attrs(args, 0, 1); }
FN(GetFileAttributesExW) { return file_attrs(args, 1, 1); }

typedef struct {
    xp_handle handle;
    DIR* dir;
    char *dir_path, *pattern;
    pthread_mutex_t lock;
} find_file;

static void destroy_find(xp_handle* h) {
    find_file* f = (find_file*)h;
    closedir(f->dir);
    pthread_mutex_destroy(&f->lock);
    free(f->dir_path); free(f->pattern); free(f);
}

static const char* next_utf8(const char* s) {
    if (*s) { ++s; while (((uint8_t)*s & 0xc0) == 0x80) ++s; }
    return s;
}
static int wild_match(const char* pattern, const char* name) {
    const char *star = NULL, *retry = NULL;
    if (!strcmp(pattern, "*.*")) pattern = "*";
    while (*name) {
        if (*pattern == '*') { star = ++pattern; retry = name; }
        else if (*pattern == '?') { ++pattern; name = next_utf8(name); }
        else if (*pattern && !strncasecmp(pattern, name, 1)) { ++pattern; ++name; }
        else if (star) { pattern = star; name = retry = next_utf8(retry); }
        else return 0;
    }
    while (*pattern == '*') ++pattern;
    return !*pattern;
}

static int find_next(find_file* f, void* out, int wide) {
    pthread_mutex_lock(&f->lock);
    struct dirent* e;
    int found = 0;
    while ((e = readdir(f->dir))) {
        if (!wild_match(f->pattern, e->d_name)) continue;
        size_t n = strlen(f->dir_path) + strlen(e->d_name) + 2;
        char* name = malloc(n);
        if (!name) { xp_set_error(WIN_NOT_ENOUGH_MEMORY); break; }
        snprintf(name, n, "%s/%s", f->dir_path, e->d_name);
        struct stat st;
        int ok = !stat(name, &st);
        free(name);
        if (!ok) continue;
        memset(out, 0, wide ? 592 : 320);
        char* filename = (char*)out + 44;
        if (wide) ok = xp_to_wide(65001, 0, e->d_name, -1, (uint16_t*)filename, 260);
        else {
            int len;
            uint16_t* text = xp_widen(65001, e->d_name, -1, &len);
            ok = text && xp_from_wide(0, 0, text, len, filename, 260, NULL, NULL);
            free(text);
        }
        if (!ok) continue;
        stat_data(out, &st);
        found = 1;
        break;
    }
    if (!e) xp_set_error(WIN_NO_MORE_FILES);
    pthread_mutex_unlock(&f->lock);
    return found;
}

static uint32_t find_first(const void* name, void* out, int wide) {
    if (!out) return xp_error(WIN_INVALID_PARAMETER, INVALID);
    char* path = xp_file_path(name, wide);
    if (!path) return INVALID;
    char* slash = strrchr(path, '/'), *pattern = strdup(slash ? slash + 1 : path);
    if (slash) slash[1] = 0;
    else { free(path); path = strdup("."); }
    if (!path || !pattern) { free(path); free(pattern); return xp_error(WIN_NOT_ENOUGH_MEMORY, INVALID); }
    DIR* dir = opendir(path);
    if (!dir) { free(path); free(pattern); return xp_error(WIN_PATH_NOT_FOUND, INVALID); }
    find_file* f = calloc(1, sizeof *f);
    if (!f) { closedir(dir); free(path); free(pattern); return xp_error(WIN_NOT_ENOUGH_MEMORY, INVALID); }
    f->dir = dir; f->dir_path = path; f->pattern = pattern;
    pthread_mutex_init(&f->lock, NULL);
    if (!find_next(f, out, wide)) { destroy_find(&f->handle); return xp_error(WIN_FILE_NOT_FOUND, INVALID); }
    uint32_t id = xp_handle_new(&f->handle, XP_FIND, destroy_find);
    if (!id) { destroy_find(&f->handle); return INVALID; }
    return id;
}
FN(FindFirstFileA) { return find_first(P(0), P(1), 0); }
FN(FindFirstFileW) { return find_first(P(0), P(1), 1); }
FN(FindFirstFileExA) { return A(1) > 1 || A(3) ? xp_error(WIN_NOT_SUPPORTED, INVALID) : find_first(P(0), P(2), 0); }
FN(FindFirstFileExW) { return A(1) > 1 || A(3) ? xp_error(WIN_NOT_SUPPORTED, INVALID) : find_first(P(0), P(2), 1); }
static uint32_t find_continue(uint32_t* args, int wide) {
    if (!P(1)) return xp_error(WIN_INVALID_PARAMETER, 0);
    find_file* f = (find_file*)xp_handle_get(A(0), XP_FIND);
    if (!f) return 0;
    int ok = find_next(f, P(1), wide);
    xp_handle_put(&f->handle);
    return ok;
}
FN(FindNextFileA) { return find_continue(args, 0); }
FN(FindNextFileW) { return find_continue(args, 1); }
FN(FindClose) { return xp_handle_close(A(0), XP_FIND); }

enum { DELETE, MKDIR, RMDIR, SET_CWD };
static uint32_t delete_file(const char* path) {
    struct stat st;
    pthread_mutex_lock(&files_lock);
    uint32_t error = 0;
    if (!lstat(path, &st)) {
        for (file* f = opened; f; f = f->next) {
            if (!(f->share & 4) && same_file(f, &st, path)) {
                error = WIN_SHARING_VIOLATION;
                break;
            }
        }
    }
    if (!error && unlink(path)) error = xp_errno(errno);
    pthread_mutex_unlock(&files_lock);
    return error;
}

static uint32_t path_op(const void* input, int wide, unsigned op) {
    char* path = xp_file_path(input, wide);
    if (!path) return 0;
    int status = 0;
    if (op == DELETE) {
        uint32_t error = delete_file(path);
        free(path);
        return error ? xp_error(error, 0) : 1;
    }
    if (op == MKDIR) status = mkdir(path, 0777);
    if (op == RMDIR) status = rmdir(path);
    if (op == SET_CWD) {
        struct stat st;
        status = stat(path, &st);
        if (!status && !S_ISDIR(st.st_mode)) { status = -1; errno = ENOTDIR; }
        if (!status) {
            pthread_mutex_lock(&files_lock);
            char* old = current_dir; current_dir = path; path = old;
            pthread_mutex_unlock(&files_lock);
        }
    }
    uint32_t ok = status ? file_err(0) : 1;
    free(path);
    return ok;
}
#define PATH_OP(name, wide, op) FN(name) { return path_op(P(0), wide, op); }
PATH_OP(DeleteFileA, 0, DELETE)
PATH_OP(DeleteFileW, 1, DELETE)
PATH_OP(CreateDirectoryA, 0, MKDIR)
PATH_OP(CreateDirectoryW, 1, MKDIR)
PATH_OP(RemoveDirectoryA, 0, RMDIR)
PATH_OP(RemoveDirectoryW, 1, RMDIR)
PATH_OP(SetCurrentDirectoryA, 0, SET_CWD)
PATH_OP(SetCurrentDirectoryW, 1, SET_CWD)

static uint32_t text_out(const char* utf8, void* out, uint32_t cap, int wide) {
    int n;
    if (wide) {
        n = xp_to_wide(65001, 0, utf8, -1, NULL, 0);
        if (n && out && cap >= (uint32_t)n) xp_to_wide(65001, 0, utf8, -1, out, cap);
    } else {
        int len;
        uint16_t* text = xp_widen(65001, utf8, -1, &len);
        n = text ? xp_from_wide(0, 0, text, len, NULL, 0, NULL, NULL) : 0;
        if (n && out && cap >= (uint32_t)n) xp_from_wide(0, 0, text, len, out, cap, NULL, NULL);
        free(text);
    }
    return n && cap >= (uint32_t)n ? n - 1 : n;
}

static uint32_t cwd(uint32_t* args, int wide) {
    char buffer[1024];
    pthread_mutex_lock(&files_lock);
    const char* path = current_dir ? current_dir : getcwd(buffer, sizeof buffer);
    uint32_t n = text_out(path ? path : ".", P(1), A(0), wide);
    pthread_mutex_unlock(&files_lock);
    return n;
}
FN(GetCurrentDirectoryA) { return cwd(args, 0); }
FN(GetCurrentDirectoryW) { return cwd(args, 1); }

static uint32_t std_handles[3];
static pthread_once_t std_once = PTHREAD_ONCE_INIT;
static void init_std(void) {
    for (int i = 0; i < 3; ++i) {
        file* f = calloc(1, sizeof *f);
        if (!f) continue;
        f->fd = dup(i);
        if (f->fd < 0) { free(f); continue; }
        f->access = i ? 2 : 1;
        std_handles[i] = xp_handle_new(&f->handle, XP_FILE, destroy_file);
        if (!std_handles[i]) { close(f->fd); free(f); }
    }
}
FN(GetStdHandle) {
    unsigned i = -10u - A(0);
    if (i >= 3) return xp_error(WIN_INVALID_PARAMETER, INVALID);
    pthread_once(&std_once, init_std);
    return __atomic_load_n(&std_handles[i], __ATOMIC_SEQ_CST);
}
FN(SetStdHandle) {
    unsigned i = -10u - A(0);
    if (i >= 3) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_once(&std_once, init_std);
    __atomic_store_n(&std_handles[i], A(1), __ATOMIC_SEQ_CST);
    return 1;
}
FN(GetConsoleCP) { return 0; } // no Windows console is attached
FN(GetConsoleMode) { return xp_error(WIN_INVALID_HANDLE, 0); }
FN(WriteConsole) { if (P(3)) *(uint32_t*)P(3) = 0; return xp_error(WIN_INVALID_HANDLE, 0); }

xp_win_api xp_files_api[] = {
    API(CreateFileA, 7), API(CreateFileW, 7), API(ReadFile, 5), API(WriteFile, 5), API(FlushFileBuffers, 1),
    API(SetFilePointer, 4), API(SetFilePointerEx, 5), API(SetEndOfFile, 1), API(GetFileSize, 2), API(GetFileSizeEx, 2),
    API(GetFileType, 1), API(GetFileTime, 4), API(GetFileAttributesA, 1), API(GetFileAttributesW, 1),
    API(GetFileAttributesExA, 3), API(GetFileAttributesExW, 3), API(DeleteFileA, 1), API(DeleteFileW, 1),
    API(FindFirstFileA, 2), API(FindFirstFileW, 2), API(FindFirstFileExA, 6), API(FindFirstFileExW, 6),
    API(FindNextFileA, 2), API(FindNextFileW, 2), API(FindClose, 1), API(CreateDirectoryA, 2), API(CreateDirectoryW, 2),
    API(RemoveDirectoryA, 1), API(RemoveDirectoryW, 1), API(GetCurrentDirectoryA, 2), API(GetCurrentDirectoryW, 2),
    API(SetCurrentDirectoryA, 1), API(SetCurrentDirectoryW, 1), API(GetStdHandle, 1), API(SetStdHandle, 2),
    API(GetConsoleCP, 0), ALIAS(GetConsoleOutputCP, GetConsoleCP, 0), API(GetConsoleMode, 2),
    ALIAS(WriteConsoleA, WriteConsole, 5), ALIAS(WriteConsoleW, WriteConsole, 5), END
};
