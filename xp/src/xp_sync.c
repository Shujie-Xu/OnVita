// Guest threads, TLS/FLS, interlocked operations and waitable kernel objects.
#include "xp_win32.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { TLS_INLINE = 64, TLS_SLOTS = 1088, FLS_SLOTS = 128 };
typedef struct { uint32_t generation, callback; int used; } slot;
typedef struct { uint32_t generation, value; } slot_value;
typedef struct thread_slots {
    struct thread_slots* next;
    slot_value tls[TLS_INLINE], fls[FLS_SLOTS];
    slot_value* expansion;
} thread_slots;
static pthread_mutex_t slot_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t slot_once = PTHREAD_ONCE_INIT;
static pthread_key_t slot_key;
static slot tls_slots[TLS_SLOTS], fls_slots[FLS_SLOTS];
static thread_slots* slot_threads;

static void slots_destroy(void* data) {
    thread_slots* t = data;
    pthread_mutex_lock(&slot_lock);
    thread_slots** link = &slot_threads;
    while (*link != t) link = &(*link)->next;
    *link = t->next;
    pthread_mutex_unlock(&slot_lock);
    free(t->expansion);
    free(t);
}

static void slots_init(void) { if (pthread_key_create(&slot_key, slots_destroy)) abort(); }

// Caller holds slot_lock across lookup and update.
static slot_value* thread_slot(int fls, uint32_t i) {
    pthread_once(&slot_once, slots_init);
    thread_slots* t = pthread_getspecific(slot_key);
    if (!t) {
        t = calloc(1, sizeof *t);
        if (!t || pthread_setspecific(slot_key, t)) { free(t); return NULL; }
        t->next = slot_threads;
        slot_threads = t;
    }
    if (fls) return &t->fls[i];
    if (i < TLS_INLINE) return &t->tls[i];
    if (!t->expansion) t->expansion = calloc(TLS_SLOTS - TLS_INLINE, sizeof *t->expansion);
    return t->expansion ? &t->expansion[i - TLS_INLINE] : NULL;
}

static uint32_t slot_alloc(slot* slots, unsigned count, uint32_t callback) {
    pthread_mutex_lock(&slot_lock);
    unsigned i;
    for (i = 0; i < count; ++i) {
        if (slots[i].used) continue;
        slots[i].used = 1;
        ++slots[i].generation;
        slots[i].callback = callback;
        break;
    }
    pthread_mutex_unlock(&slot_lock);
    return i < count ? i : xp_error(WIN_NOT_ENOUGH_MEMORY, UINT32_MAX);
}

static uint32_t slot_free(int fls, uint32_t i) {
    unsigned count = fls ? FLS_SLOTS : TLS_SLOTS;
    if (i >= count) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&slot_lock);
    slot* s = (fls ? fls_slots : tls_slots) + i;
    if (!s->used) { pthread_mutex_unlock(&slot_lock); return xp_error(WIN_INVALID_PARAMETER, 0); }
    uint32_t callback = s->callback;
    uint32_t* values = NULL;
    size_t count_values = 0;
    if (callback) {
        for (thread_slots* t = slot_threads; t; t = t->next) {
            slot_value* v = &t->fls[i];
            if (v->generation == s->generation && v->value) ++count_values;
        }
        if (count_values) {
            values = malloc(count_values * sizeof *values);
            if (!values) {
                pthread_mutex_unlock(&slot_lock);
                return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
            }
            size_t n = 0;
            for (thread_slots* t = slot_threads; t; t = t->next) {
                slot_value* v = &t->fls[i];
                if (v->generation != s->generation || !v->value) continue;
                values[n++] = v->value;
                v->value = 0;
            }
        }
    }
    s->used = 0;
    pthread_mutex_unlock(&slot_lock);
    for (size_t n = 0; n < count_values; ++n) xp_callv(callback, NULL, 1, &values[n]);
    free(values);
    return 1;
}

static uint32_t slot_get_set(int fls, uint32_t i, int set, uint32_t value) {
    if (i >= (fls ? FLS_SLOTS : TLS_SLOTS)) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&slot_lock);
    slot s = (fls ? fls_slots : tls_slots)[i];
    if (!s.used) { pthread_mutex_unlock(&slot_lock); return xp_error(WIN_INVALID_PARAMETER, 0); }
    slot_value* v = thread_slot(fls, i);
    if (!v) { pthread_mutex_unlock(&slot_lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, 0); }
    uint32_t* actual = !fls && i < TLS_INLINE ? (uint32_t*)(xp_teb() + 0xe10) + i : &v->value;
    if (v->generation != s.generation) {
        v->generation = s.generation;
        *actual = 0;
    }
    if (set) *actual = value;
    else value = *actual;
    pthread_mutex_unlock(&slot_lock);
    return set ? 1 : xp_error(0, value);
}

void xp_fls_cleanup(void) {
    pthread_once(&slot_once, slots_init);
    thread_slots* t = pthread_getspecific(slot_key);
    if (!t) return;
    for (unsigned i = 0; i < FLS_SLOTS; ++i) {
        pthread_mutex_lock(&slot_lock);
        slot s = fls_slots[i];
        slot_value* v = &t->fls[i];
        uint32_t value = 0;
        if (s.used && s.callback && v->generation == s.generation && v->value) {
            value = v->value;
            v->value = 0;
        }
        pthread_mutex_unlock(&slot_lock);
        if (value) xp_callv(s.callback, NULL, 1, &value);
    }
}

FN(TlsAlloc) { return slot_alloc(tls_slots, TLS_SLOTS, 0); }
FN(FlsAlloc) { return slot_alloc(fls_slots, FLS_SLOTS, A(0)); }
FN(TlsFree) { return slot_free(0, A(0)); }
FN(FlsFree) { return slot_free(1, A(0)); }
FN(TlsGetValue) { return slot_get_set(0, A(0), 0, 0); }
FN(FlsGetValue) { return slot_get_set(1, A(0), 0, 0); }
FN(TlsSetValue) { return slot_get_set(0, A(0), 1, A(1)); }
FN(FlsSetValue) { return slot_get_set(1, A(0), 1, A(1)); }

typedef struct { pthread_mutex_t mutex; } critical;
FN(InitializeCriticalSectionAndSpinCount) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, 0);
    critical* cs = malloc(sizeof *cs);
    if (!cs) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    pthread_mutexattr_t attr;
    int status = pthread_mutexattr_init(&attr);
    if (!status) {
        status = pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        if (!status) status = pthread_mutex_init(&cs->mutex, &attr);
        pthread_mutexattr_destroy(&attr);
    }
    if (status) { free(cs); return xp_error(xp_errno(status), 0); }
    uint32_t state[] = {GUEST(cs), UINT32_MAX, 0, 0, 0, A(1)};
    memcpy(P(0), state, sizeof state);
    return 1;
}
FN(InitializeCriticalSection) {
    uint32_t a[] = {A(0), 0};
    if (!InitializeCriticalSectionAndSpinCount(a, NULL)) xp_fail("InitializeCriticalSection failed");
    return 0;
}

static critical* critical_at(void* storage) { return *(critical**)storage; }
FN(EnterCriticalSection) {
    if (pthread_mutex_lock(&critical_at(P(0))->mutex)) xp_fail("invalid EnterCriticalSection");
    return 0;
}
FN(LeaveCriticalSection) {
    if (pthread_mutex_unlock(&critical_at(P(0))->mutex)) xp_fail("invalid LeaveCriticalSection");
    return 0;
}
FN(TryEnterCriticalSection) { return pthread_mutex_trylock(&critical_at(P(0))->mutex) == 0; }
FN(DeleteCriticalSection) {
    critical* cs = critical_at(P(0));
    if (pthread_mutex_destroy(&cs->mutex)) xp_fail("invalid DeleteCriticalSection");
    else { free(cs); memset(P(0), 0, 24); }
    return 0;
}
FN(SetCriticalSectionSpinCount) {
    uint32_t* cs = P(0), old = cs[5]; cs[5] = A(1); return old;
}

#define LOCK_OP(name, op) FN(name) { return __atomic_##op((uint32_t*)P(0), A(1), __ATOMIC_SEQ_CST); }
LOCK_OP(InterlockedExchange, exchange_n)
LOCK_OP(InterlockedExchangeAdd, fetch_add)
LOCK_OP(InterlockedAnd, fetch_and)
LOCK_OP(InterlockedOr, fetch_or)
LOCK_OP(InterlockedXor, fetch_xor)
FN(InterlockedIncrement) { return __atomic_add_fetch((uint32_t*)P(0), 1, __ATOMIC_SEQ_CST); }
FN(InterlockedDecrement) { return __atomic_sub_fetch((uint32_t*)P(0), 1, __ATOMIC_SEQ_CST); }
FN(InterlockedCompareExchange) {
    uint32_t old = A(2);
    __atomic_compare_exchange_n((uint32_t*)P(0), &old, A(1), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return old;
}
FN(InterlockedCompareExchange64) {
    uint64_t old = A(3) | (uint64_t)A(4) << 32, value = A(1) | (uint64_t)A(2) << 32;
    __atomic_compare_exchange_n((uint64_t*)P(0), &old, value, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return old;
}

// The x86 SLIST_HEADER packs Next, Depth and Sequence into one aligned word.
FN(InitializeSListHead) {
    __atomic_store_n((uint64_t*)P(0), 0, __ATOMIC_SEQ_CST);
    return 0;
}
FN(QueryDepthSList) {
    return (uint16_t)(__atomic_load_n((uint64_t*)P(0), __ATOMIC_SEQ_CST) >> 32);
}
FN(InterlockedFlushSList) {
    uint64_t* head = P(0), old = __atomic_load_n(head, __ATOMIC_SEQ_CST);
    do {
        if (!(uint32_t)old) return 0;
    } while (!__atomic_compare_exchange_n(head, &old, ((old >> 48) + 1) << 48,
                                          0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    return (uint32_t)old;
}
FN(InterlockedPushEntrySList) {
    uint64_t* head = P(0), old = __atomic_load_n(head, __ATOMIC_SEQ_CST);
    uint64_t next;
    do {
        *(uint32_t*)P(1) = (uint32_t)old;
        next = (((old >> 48) + 1) << 48) | (uint64_t)(uint16_t)((old >> 32) + 1) << 32 | A(1);
    } while (!__atomic_compare_exchange_n(head, &old, next, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    return (uint32_t)old;
}

typedef struct waitable {
    xp_handle handle;
    struct waitable* next;
    uint32_t owner, count, limit, value, id, start, parameter;
    int manual, abandoned, finished, suspended;
} waitable;

static waitable* objects;
static pthread_mutex_t wait_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wait_changed = PTHREAD_COND_INITIALIZER;

static void waitable_destroy(xp_handle* handle) {
    waitable* w = (waitable*)handle;
    pthread_mutex_lock(&wait_lock);
    waitable** link = &objects;
    while (*link && *link != w) link = &(*link)->next;
    if (*link) *link = w->next;
    pthread_mutex_unlock(&wait_lock);
    free(w->handle.name);
    free(w);
}

static uint32_t make_waitable(unsigned type, char* name, waitable init, int open_only) {
    pthread_mutex_lock(&wait_lock);
    uint32_t error;
    uint32_t id = xp_handle_named(name, type, &error);
    if (error == WIN_FILE_NOT_FOUND && !open_only) {
        waitable* w = malloc(sizeof *w);
        if (w) {
            *w = init;
            w->handle.name = name;
            id = xp_handle_new(&w->handle, type, waitable_destroy);
            if (id) {
                name = NULL;
                w->next = objects;
                objects = w;
            } else free(w);
        }
        error = id ? 0 : WIN_NOT_ENOUGH_MEMORY;
    }
    pthread_mutex_unlock(&wait_lock);
    free(name);
    if (!open_only || !id) xp_set_error(error);
    return id;
}

static char* object_name(const void* name, int wide) {
    return !name ? NULL : wide ? xp_utf8(name) : strdup(name);
}

static uint32_t create_event(uint32_t* args, int wide) {
    char* name = object_name(P(3), wide);
    if (P(3) && !name) return 0;
    return make_waitable(XP_EVENT, name, (waitable){.manual = !!A(1), .count = !!A(2)}, 0);
}
FN(CreateEventA) { return create_event(args, 0); }
FN(CreateEventW) { return create_event(args, 1); }
static uint32_t create_mutex(uint32_t* args, int wide) {
    char* name = object_name(P(2), wide);
    if (P(2) && !name) return 0;
    return make_waitable(XP_MUTEX, name, (waitable){.owner = A(1) ? xp_thread_id() : 0, .count = !!A(1)}, 0);
}
FN(CreateMutexA) { return create_mutex(args, 0); }
FN(CreateMutexW) { return create_mutex(args, 1); }

static uint32_t create_sem(uint32_t* args, int wide) {
    if ((int32_t)A(1) < 0 || (int32_t)A(2) <= 0 || A(1) > A(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    char* name = object_name(P(3), wide);
    if (P(3) && !name) return 0;
    return make_waitable(XP_SEMAPHORE, name, (waitable){.count = A(1), .limit = A(2)}, 0);
}
FN(CreateSemaphoreA) { return create_sem(args, 0); }
FN(CreateSemaphoreW) { return create_sem(args, 1); }

#define OPEN_OBJECT(name, kind, wide) FN(name) { \
    if (!P(2)) return xp_error(WIN_INVALID_PARAMETER, 0); \
    char* text = object_name(P(2), wide); \
    return text ? make_waitable(kind, text, (waitable){0}, 1) : 0; }
OPEN_OBJECT(OpenEventA, XP_EVENT, 0)
OPEN_OBJECT(OpenEventW, XP_EVENT, 1)
OPEN_OBJECT(OpenMutexA, XP_MUTEX, 0)
OPEN_OBJECT(OpenMutexW, XP_MUTEX, 1)
OPEN_OBJECT(OpenSemaphoreA, XP_SEMAPHORE, 0)
OPEN_OBJECT(OpenSemaphoreW, XP_SEMAPHORE, 1)

static uint32_t event_set(uint32_t id, unsigned count) {
    waitable* w = (waitable*)xp_handle_get(id, XP_EVENT);
    if (!w) return 0;
    pthread_mutex_lock(&wait_lock);
    w->count = count;
    if (count) pthread_cond_broadcast(&wait_changed);
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return 1;
}
FN(SetEvent) { return event_set(A(0), 1); }
FN(ResetEvent) { return event_set(A(0), 0); }
FN(ReleaseMutex) {
    waitable* w = (waitable*)xp_handle_get(A(0), XP_MUTEX);
    if (!w) return 0;
    pthread_mutex_lock(&wait_lock);
    int owned = w->owner == xp_thread_id();
    if (owned && !--w->count) { w->owner = 0; pthread_cond_broadcast(&wait_changed); }
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return owned ? 1 : xp_error(WIN_NOT_OWNER, 0);
}
FN(ReleaseSemaphore) {
    waitable* w = (waitable*)xp_handle_get(A(0), XP_SEMAPHORE);
    if (!w) return 0;
    pthread_mutex_lock(&wait_lock);
    int ok = (int32_t)A(1) > 0 && A(1) <= w->limit - w->count;
    if (ok) {
        if (P(2)) *(uint32_t*)P(2) = w->count;
        w->count += A(1);
        pthread_cond_broadcast(&wait_changed);
    }
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return ok ? 1 : xp_error(298, 0); // ERROR_TOO_MANY_POSTS
}

enum { WAIT_ABANDONED = 0x80, WAIT_TIMEOUT = 258 };
static int ready(const waitable* w, uint32_t self) {
    switch (w->handle.type) {
    case XP_THREAD: return w->finished;
    case XP_MUTEX: return !w->owner || w->owner == self;
    default: return w->count != 0; // semaphore or event
    }
}
static int consume(waitable* w, uint32_t self) {
    switch (w->handle.type) {
    case XP_MUTEX: {
        int abandoned = w->abandoned;
        w->owner = self;
        ++w->count;
        w->abandoned = 0;
        return abandoned;
    }
    case XP_EVENT:
        if (!w->manual) w->count = 0;
        break;
    case XP_SEMAPHORE: --w->count; break;
    }
    return 0;
}

uint32_t xp_wait_for(uint32_t count, const uint32_t* handles, int all, uint32_t ms) {
    if (!count || count > 64 || !handles) return xp_error(WIN_INVALID_PARAMETER, UINT32_MAX);
    waitable* objects_to_wait[64];
    unsigned n = 0;
    uint32_t result = UINT32_MAX;
    for (; n < count; ++n) {
        xp_handle* h = xp_handle_get(handles[n], 0);
        if (!h) goto done;
        if (h->type < XP_EVENT || h->type > XP_SEMAPHORE) {
            xp_handle_put(h); xp_set_error(WIN_INVALID_HANDLE); goto done;
        }
        objects_to_wait[n] = (waitable*)h;
        if (all) {
            for (unsigned i = 0; i < n; ++i) {
                if (objects_to_wait[i] != (waitable*)h) continue;
                xp_handle_put(h); xp_set_error(WIN_INVALID_PARAMETER); goto done;
            }
        }
    }
    struct timespec deadline = {0};
    if (ms && ms != UINT32_MAX) {
        clock_gettime(CLOCK_REALTIME, &deadline);
        uint32_t ns = deadline.tv_nsec + ms % 1000 * 1000000u;
        deadline.tv_sec += ms / 1000 + ns / 1000000000;
        deadline.tv_nsec = ns % 1000000000;
    }
    uint32_t self = xp_thread_id();
    pthread_mutex_lock(&wait_lock);
    int status = 0;
    for (;;) {
        unsigned i = 0;
        while (i < count && ready(objects_to_wait[i], self) == all) ++i;
        if (!all && i < count) { result = i + (consume(objects_to_wait[i], self) ? WAIT_ABANDONED : 0); break; }
        if (all && i == count) {
            result = 0;
            for (i = 0; i < count; ++i) if (consume(objects_to_wait[i], self) && !result) result = WAIT_ABANDONED + i;
            break;
        }
        if (!ms || status == ETIMEDOUT) { result = WAIT_TIMEOUT; break; }
        if (status) { xp_set_error(xp_errno(status)); break; }
        status = ms == UINT32_MAX ? pthread_cond_wait(&wait_changed, &wait_lock) :
                                   pthread_cond_timedwait(&wait_changed, &wait_lock, &deadline);
    }
    pthread_mutex_unlock(&wait_lock);
done:
    while (n) xp_handle_put(&objects_to_wait[--n]->handle);
    return result;
}

FN(WaitForSingleObject) { return xp_wait_for(1, args, 0, A(1)); }
FN(WaitForSingleObjectEx) { return WaitForSingleObject(args, NULL); }
FN(WaitForMultipleObjects) { return xp_wait_for(A(0), P(1), !!A(2), A(3)); }
FN(WaitForMultipleObjectsEx) { return WaitForMultipleObjects(args, NULL); }

static void sleep_ms(uint32_t ms) {
    if (!ms) { sched_yield(); return; }
    struct timespec delay = {ms / 1000, ms % 1000 * 1000000u};
    while (nanosleep(&delay, &delay) == -1 && errno == EINTR) {}
}
FN(Sleep) { sleep_ms(A(0)); return 0; }
FN(SleepEx) { return Sleep(args, NULL); }
FN(SwitchToThread) { sched_yield(); return 1; }

static void* worker(void* arg) {
    waitable* w = arg;
    uint32_t self = xp_thread_id(), result = 0;
    pthread_mutex_lock(&wait_lock);
    w->id = self;
    pthread_cond_broadcast(&wait_changed);
    while (w->suspended) pthread_cond_wait(&wait_changed, &wait_lock);
    pthread_mutex_unlock(&wait_lock);
    if (!xp_dll_thread_notify(2) || !xp_callv(w->start, &result, 1, &w->parameter)) {
        fprintf(stderr, "xp guest thread %u: %s\n", self, xp_last_failure());
        result = UINT32_MAX;
    }
    xp_fls_cleanup();
    xp_dll_thread_notify(3);
    pthread_mutex_lock(&wait_lock);
    for (waitable* mutex = objects; mutex; mutex = mutex->next) {
        if (mutex->handle.type != XP_MUTEX || mutex->owner != self) continue;
        mutex->owner = mutex->count = 0;
        mutex->abandoned = 1;
    }
    w->value = result;
    w->finished = 1;
    pthread_cond_broadcast(&wait_changed);
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return NULL;
}

FN(CreateThread) {
    if (!A(2) || (A(4) & ~(4u | 0x10000u))) return xp_error(WIN_INVALID_PARAMETER, 0);
    waitable* w = calloc(1, sizeof *w);
    if (!w) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    w->start = A(2);
    w->parameter = A(3);
    w->suspended = !!(A(4) & 4);
    w->handle.refs = 1; // worker retains its object even when the caller closes the handle
    uint32_t id = xp_handle_new(&w->handle, XP_THREAD, waitable_destroy);
    if (!id) { free(w); return 0; }
    pthread_t thread;
    int status = pthread_create(&thread, NULL, worker, w);
    if (status) {
        xp_handle_close(id, XP_THREAD);
        xp_handle_put(&w->handle);
        return xp_error(xp_errno(status), 0);
    }
    pthread_detach(thread);
    pthread_mutex_lock(&wait_lock);
    while (!w->id) pthread_cond_wait(&wait_changed, &wait_lock);
    if (P(5)) *(uint32_t*)P(5) = w->id;
    pthread_mutex_unlock(&wait_lock);
    return id;
}
FN(ResumeThread) {
    waitable* w = (waitable*)xp_handle_get(A(0), XP_THREAD);
    if (!w) return UINT32_MAX;
    pthread_mutex_lock(&wait_lock);
    int prior = w->suspended;
    w->suspended = 0;
    if (prior) pthread_cond_broadcast(&wait_changed);
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return prior;
}
FN(GetExitCodeThread) {
    if (!P(1)) return xp_error(WIN_INVALID_PARAMETER, 0);
    waitable* w = (waitable*)xp_handle_get(A(0), XP_THREAD);
    if (!w) return 0;
    pthread_mutex_lock(&wait_lock);
    *(uint32_t*)P(1) = w->finished ? w->value : 259;
    pthread_mutex_unlock(&wait_lock);
    xp_handle_put(&w->handle);
    return 1;
}

xp_win_api xp_sync_api[] = {
    API(TlsAlloc, 0), API(TlsFree, 1), API(TlsGetValue, 1), API(TlsSetValue, 2),
    API(FlsAlloc, 1), API(FlsFree, 1), API(FlsGetValue, 1), API(FlsSetValue, 2),
    API(InitializeCriticalSection, 1), API(InitializeCriticalSectionAndSpinCount, 2),
    ALIAS(InitializeCriticalSectionEx, InitializeCriticalSectionAndSpinCount, 3),
    API(DeleteCriticalSection, 1), API(EnterCriticalSection, 1), API(TryEnterCriticalSection, 1),
    API(LeaveCriticalSection, 1), API(SetCriticalSectionSpinCount, 2), API(InterlockedIncrement, 1),
    API(InterlockedDecrement, 1), API(InterlockedCompareExchange, 3), API(InterlockedCompareExchange64, 5),
    ALIAS(InterlockedCompareExchangePointer, InterlockedCompareExchange, 3), API(InterlockedExchange, 2),
    ALIAS(InterlockedExchangePointer, InterlockedExchange, 2), API(InterlockedExchangeAdd, 2),
    API(InterlockedAnd, 2), API(InterlockedOr, 2), API(InterlockedXor, 2),
    API(InitializeSListHead, 1), API(QueryDepthSList, 1),
    API(InterlockedFlushSList, 1), API(InterlockedPushEntrySList, 2),
    API(CreateEventA, 4), API(CreateEventW, 4), API(OpenEventA, 3), API(OpenEventW, 3),
    API(SetEvent, 1), API(ResetEvent, 1), API(CreateMutexA, 3), API(CreateMutexW, 3),
    API(OpenMutexA, 3), API(OpenMutexW, 3), API(ReleaseMutex, 1),
    API(CreateSemaphoreA, 4), API(CreateSemaphoreW, 4), API(OpenSemaphoreA, 3),
    API(OpenSemaphoreW, 3), API(ReleaseSemaphore, 3), API(WaitForSingleObject, 2), API(WaitForSingleObjectEx, 3),
    API(WaitForMultipleObjects, 4), API(WaitForMultipleObjectsEx, 5), API(Sleep, 1), API(SleepEx, 2),
    API(SwitchToThread, 0), API(CreateThread, 6), API(ResumeThread, 1), API(GetExitCodeThread, 2), END
};
