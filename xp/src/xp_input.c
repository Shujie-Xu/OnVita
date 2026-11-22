// Host-backed XInput and device-free DirectInput 8.
#include "xp_win32.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { DEVICE_NOT_CONNECTED = 1167, NO_KEYSTROKE = 4306, ANY_USER = 255 };
typedef struct { uint16_t left, right; } vibration;
typedef struct {
    uint8_t type, subtype;
    uint16_t flags;
    xp_xinput_gamepad gamepad;
    vibration motors;
} capabilities;
typedef struct {
    uint16_t vk, unicode, flags;
    uint8_t index, hid;
} keystroke;

_Static_assert(sizeof(xp_xinput_state) == 16 && sizeof(capabilities) == 20 && sizeof(keystroke) == 8,
               "XInput ABI");

static struct {
    pthread_mutex_t lock;
    xp_xinput_poll poll;
    xp_xinput_vibrate vibrate;
    void* user;
    vibration motors;
    int disabled;
    uint32_t packet, packet_offset;
    uint32_t keys; // Delivered key-downs, retained while input is disabled.
    uint32_t repeat_at[32];
} pad = {.lock = PTHREAD_MUTEX_INITIALIZER};

void xp_set_xinput(xp_xinput_poll poll, xp_xinput_vibrate vibrate, void* user) {
    pthread_mutex_lock(&pad.lock);
    if (pad.vibrate && (pad.motors.left || pad.motors.right)) pad.vibrate(pad.user, 0, 0);
    pad.poll = poll;
    pad.vibrate = poll ? vibrate : NULL;
    pad.user = user;
    pad.motors = (vibration){0};
    pad.packet = pad.packet_offset = 0;
    pad.keys = 0;
    pthread_mutex_unlock(&pad.lock);
}

static int poll_pad(uint32_t index, xp_xinput_state* state) {
    if (index) return 0;
    *state = (xp_xinput_state){0};
    if (!pad.poll || !pad.poll(pad.user, state)) {
        pad.keys = 0;
        return 0;
    }
    if (pad.disabled) state->gamepad = (xp_xinput_gamepad){0};
    return 1;
}

FN(XInputGetState) {
    if (!P(1)) return WIN_INVALID_PARAMETER;
    xp_xinput_state state;
    pthread_mutex_lock(&pad.lock);
    int connected = poll_pad(A(0), &state);
    if (connected) {
        if (!pad.disabled) pad.packet = state.packet_number + pad.packet_offset;
        state.packet_number = pad.packet;
    }
    pthread_mutex_unlock(&pad.lock);
    if (!connected) return DEVICE_NOT_CONNECTED;
    memcpy(P(1), &state, sizeof state);
    return 0;
}

FN(XInputSetState) {
    if (!P(1)) return WIN_INVALID_PARAMETER;
    xp_xinput_state state;
    pthread_mutex_lock(&pad.lock);
    int connected = poll_pad(A(0), &state);
    if (connected) {
        memcpy(&pad.motors, P(1), sizeof pad.motors);
        if (!pad.disabled && pad.vibrate) pad.vibrate(pad.user, pad.motors.left, pad.motors.right);
    }
    pthread_mutex_unlock(&pad.lock);
    return connected ? 0 : DEVICE_NOT_CONNECTED;
}

FN(XInputEnable) {
    pthread_mutex_lock(&pad.lock);
    int disabled = !A(0);
    if (disabled != pad.disabled) {
        pad.disabled = disabled;
        if (disabled) ++pad.packet;
        xp_xinput_state state;
        if (poll_pad(0, &state)) {
            // Make the neutral-to-live transition visible to packet-number users.
            if (!disabled) pad.packet_offset = ++pad.packet - state.packet_number;
            vibration motors = disabled ? (vibration){0} : pad.motors;
            if (pad.vibrate) pad.vibrate(pad.user, motors.left, motors.right);
        }
    }
    pthread_mutex_unlock(&pad.lock);
    return 0;
}

FN(XInputGetCapabilities) {
    if (!P(2) || A(1) > 1) return WIN_INVALID_PARAMETER;
    xp_xinput_state state;
    pthread_mutex_lock(&pad.lock);
    int connected = poll_pad(A(0), &state), rumble = pad.vibrate != NULL;
    pthread_mutex_unlock(&pad.lock);
    if (!connected) return DEVICE_NOT_CONNECTED;
    capabilities caps = {1, 1, rumble, {0xf3ff, 255, 255, -1, -1, -1, -1},
                         {rumble ? 65535 : 0, rumble ? 65535 : 0}};
    memcpy(P(2), &caps, sizeof caps);
    return 0;
}

static int pad_connected(uint32_t index) {
    xp_xinput_state state;
    pthread_mutex_lock(&pad.lock);
    int connected = poll_pad(index, &state);
    pthread_mutex_unlock(&pad.lock);
    return connected;
}

FN(XInputGetBatteryInformation) {
    if (!P(2) || A(1) > 1) return WIN_INVALID_PARAMETER;
    if (!pad_connected(A(0))) return DEVICE_NOT_CONNECTED;
    // The virtual pad is wired. It exposes no headset.
    uint8_t battery[2] = {A(1) ? 0 : 1, A(1) ? 0 : 3};
    memcpy(P(2), battery, sizeof battery);
    return 0;
}

FN(XInputGetDSoundAudioDeviceGuids) {
    if (!pad_connected(A(0))) return DEVICE_NOT_CONNECTED;
    if (P(1)) memset(P(1), 0, 16);
    if (P(2)) memset(P(2), 0, 16);
    return 0;
}

static void empty_device_id(uint16_t* id, uint32_t* length) {
    if (!length) return;
    if (id && *length) *id = 0;
    *length = 0;
}

FN(XInputGetAudioDeviceIds) {
    if (!pad_connected(A(0))) return DEVICE_NOT_CONNECTED;
    empty_device_id(P(1), P(2));
    empty_device_id(P(3), P(4));
    return 0;
}

static uint32_t stick_key(int x, int y, int deadzone) {
    int horizontal = (x > deadzone) - (x < -deadzone);
    int vertical = (y > deadzone) - (y < -deadzone);
    static const uint8_t keys[3][3] = {{7, 1, 6}, {3, 0, 2}, {4, 0, 5}};
    return horizontal || vertical ? 1u << keys[vertical + 1][horizontal + 1] : 0;
}

static uint32_t pressed_keys(const xp_xinput_gamepad* state) {
    return (state->buttons & 0x03ff) | ((state->buttons & 0xf000) >> 2) |
           ((uint32_t)(state->left_trigger > 30) << 14) | ((uint32_t)(state->right_trigger > 30) << 15) |
           (stick_key(state->left_x, state->left_y, 7849) << 16) |
           (stick_key(state->right_x, state->right_y, 8689) << 24);
}

static uint32_t next_keystroke(const xp_xinput_gamepad* state, keystroke* out) {
    static const uint16_t vk[] = {
        0x5810, 0x5811, 0x5812, 0x5813, 0x5814, 0x5815, 0x5816, 0x5817,
        0x5805, 0x5804, 0x5800, 0x5801, 0x5802, 0x5803, 0x5806, 0x5807,
        0x5820, 0x5821, 0x5822, 0x5823, 0x5824, 0x5825, 0x5826, 0x5827,
        0x5830, 0x5831, 0x5832, 0x5833, 0x5834, 0x5835, 0x5836, 0x5837
    };
    uint32_t current = pressed_keys(state), released = pad.keys & ~current, pressed = current & ~pad.keys;
    uint32_t now = xp_ticks() / 1000000;
    unsigned key, flags;
    if (released) {
        key = __builtin_ctz(released);
        pad.keys &= ~(1u << key);
        flags = 2;
    } else if (pressed) {
        key = __builtin_ctz(pressed);
        pad.keys |= 1u << key;
        pad.repeat_at[key] = now + 500;
        flags = 1;
    } else {
        for (;;) {
            if (!current) return NO_KEYSTROKE;
            key = __builtin_ctz(current);
            if ((int32_t)(now - pad.repeat_at[key]) >= 0) break;
            current &= current - 1;
        }
        pad.repeat_at[key] = now + 100;
        flags = 1 | 4;
    }
    *out = (keystroke){.vk = vk[key], .flags = flags};
    return 0;
}

FN(XInputGetKeystroke) {
    if (!P(2) || A(1)) return WIN_INVALID_PARAMETER;
    xp_xinput_state state;
    pthread_mutex_lock(&pad.lock);
    int connected = poll_pad(A(0) == ANY_USER ? 0 : A(0), &state);
    keystroke key;
    uint32_t result = !connected ? DEVICE_NOT_CONNECTED : pad.disabled ? NO_KEYSTROKE :
                      next_keystroke(&state.gamepad, &key);
    pthread_mutex_unlock(&pad.lock);
    if (!result) memcpy(P(2), &key, sizeof key);
    return result;
}

xp_win_api xp_xinput_api[] = {API(XInputGetState, 2), API(XInputSetState, 2), API(XInputGetCapabilities, 3), END};
xp_win_api xp_xinput_enable_api[] = {API(XInputEnable, 1), END};
xp_win_api xp_xinput_dsound_api[] = {API(XInputGetDSoundAudioDeviceGuids, 3), END};
xp_win_api xp_xinput_audio_api[] = {API(XInputGetAudioDeviceIds, 5), END};
xp_win_api xp_xinput_extended_api[] = {API(XInputGetBatteryInformation, 3), API(XInputGetKeystroke, 3), END};

enum {
    E_NOTIMPL = 0x80004001, E_NOINTERFACE = 0x80004002, E_POINTER = 0x80004003,
    E_OUTOFMEMORY = 0x8007000e, E_INVALIDARG = 0x80070057, DIERR_NOAGGREGATION = 0x80040110,
    DIERR_DEVICENOTREG = 0x80040154, DIERR_NOTFOUND = 0x80070002, DIERR_NOTINITIALIZED = 0x80070015,
    DIERR_NOTACQUIRED = 0x8007000c, DIERR_NOMOREITEMS = 0x80070103, DIERR_READONLY = 0x80070005,
    DIERR_CANCELLED = 0x80040401, DIERR_OLDDIRECTINPUTVERSION = 0x8007047e, DIERR_BETADIRECTINPUTVERSION = 0x80070481
};
enum { INPUT_ANSI, INPUT_WIDE, INPUT_JOY, INPUT_UNKNOWN };
static const uint32_t input_iids[][4] = {
    [INPUT_ANSI]    = {0xbf798030, 0x4da2483a, 0x645d99aa, 0x009736ed},
    [INPUT_WIDE]    = {0xbf798031, 0x4da2483a, 0x645d99aa, 0x009736ed},
    [INPUT_JOY]     = {0xeb0d7dfa, 0x4f271990, 0xf2edd6b4, 0x4ca4c4ee},
    [INPUT_UNKNOWN] = {0, 0, 0x000000c0, 0x46000000}
};

typedef struct {
    const uint32_t* vtable;
    struct direct_input* owner;
} input_interface;
typedef struct direct_input {
    input_interface interfaces[INPUT_UNKNOWN];
    uint32_t refs;
    int joy_acquired;
} direct_input;

FN(input_add_ref) {
    direct_input* input = ((input_interface*)P(0))->owner;
    return __atomic_add_fetch(&input->refs, 1, __ATOMIC_RELAXED);
}

FN(input_release) {
    direct_input* input = ((input_interface*)P(0))->owner;
    uint32_t refs = __atomic_sub_fetch(&input->refs, 1, __ATOMIC_ACQ_REL);
    if (!refs) free(input);
    return refs;
}

static int input_iid(const void* iid) {
    for (unsigned i = 0; i < sizeof input_iids / sizeof *input_iids; ++i)
        if (!memcmp(iid, input_iids[i], sizeof input_iids[i])) return i;
    return -1;
}

FN(input_query_interface) {
    if (!P(1) || !P(2)) return E_POINTER;
    uint32_t* out = P(2);
    *out = 0;
    int iid = input_iid(P(1));
    if (iid < 0) return E_NOINTERFACE;
    direct_input* input = ((input_interface*)P(0))->owner;
    // The ANSI interface is the canonical IUnknown for all three interfaces.
    *out = GUEST(&input->interfaces[iid == INPUT_UNKNOWN ? INPUT_ANSI : iid]);
    input_add_ref(args, NULL);
    return 0;
}

FN(input_create_device) {
    if (!P(2)) return E_POINTER;
    *(uint32_t*)P(2) = 0;
    if (!P(1)) return E_POINTER;
    return P(3) ? DIERR_NOAGGREGATION : DIERR_DEVICENOTREG;
}

FN(input_enum_devices) { return P(2) && !(A(4) & ~0x70101u) ? 0 : E_INVALIDARG; }
FN(input_device_status) { return P(1) ? DIERR_DEVICENOTREG : E_POINTER; }
FN(input_control_panel) { return A(2) ? E_INVALIDARG : E_NOTIMPL; }
FN(input_find_device) { return P(1) && P(2) && P(3) ? DIERR_NOTFOUND : E_POINTER; }
FN(input_enum_semantics) { return P(2) && P(3) && !(A(5) & ~0x7110u) ? 0 : E_INVALIDARG; }
FN(input_configure_devices) { return E_NOTIMPL; }

static uint32_t input_version(uint32_t instance, uint32_t version) {
    if (!instance) return E_INVALIDARG;
    if (!version) return DIERR_NOTINITIALIZED;
    if (version < 0x0800) return DIERR_BETADIRECTINPUTVERSION;
    return version == 0x0800 ? 0 : DIERR_OLDDIRECTINPUTVERSION;
}

FN(input_initialize) { return input_version(A(1), A(2)); }

FN(joy_acquire) {
    direct_input* input = ((input_interface*)P(0))->owner;
    __atomic_store_n(&input->joy_acquired, 1, __ATOMIC_RELAXED);
    return 0;
}
FN(joy_unacquire) {
    direct_input* input = ((input_interface*)P(0))->owner;
    __atomic_store_n(&input->joy_acquired, 0, __ATOMIC_RELAXED);
    return 0;
}
static int joy_acquired(const input_interface* iface) {
    return __atomic_load_n(&iface->owner->joy_acquired, __ATOMIC_RELAXED);
}

FN(joy_noop) { return 0; }
FN(joy_enum_types) { return P(1) ? 0 : E_INVALIDARG; }
FN(joy_get_type_info) { return P(1) && P(2) ? DIERR_NOTFOUND : E_INVALIDARG; }
FN(joy_get_config) { return P(2) ? DIERR_NOMOREITEMS : E_INVALIDARG; }
FN(joy_get_user_values) { return E_INVALIDARG; }
// The type store is read-only and there are no joystick or user records to update.
FN(joy_set_type_info) {
    if (!P(1) || !P(2)) return E_INVALIDARG;
    return joy_acquired(P(0)) ? DIERR_READONLY : DIERR_NOTACQUIRED;
}
FN(joy_update_config) { return joy_acquired(P(0)) ? E_INVALIDARG : DIERR_NOTACQUIRED; }
FN(joy_add_hardware) { return P(2) ? DIERR_CANCELLED : E_INVALIDARG; }

FN(joy_open_type_key) {
    if (!P(3)) return E_INVALIDARG;
    *(uint32_t*)P(3) = 0;
    if (!P(1)) return E_INVALIDARG;
    // KEY_SET_VALUE | KEY_CREATE_SUB_KEY | KEY_CREATE_LINK | DELETE | WRITE_DAC |
    // WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL.
    const uint32_t write_access = 0x500d0026u;
    return (A(2) & write_access) && !joy_acquired(P(0)) ? DIERR_NOTACQUIRED : DIERR_NOTFOUND;
}
FN(joy_open_app_status_key) {
    if (!P(1)) return E_INVALIDARG;
    *(uint32_t*)P(1) = 0;
    return DIERR_NOTFOUND;
}

static uint32_t input_vtable[11];
static uint32_t joy_vtable[19];

static void init_input_vtables(void) {
    static const xp_win_api input_methods[] = {
        ALIAS(QueryInterface, input_query_interface, 3), ALIAS(AddRef, input_add_ref, 1),
        ALIAS(Release, input_release, 1), ALIAS(CreateDevice, input_create_device, 4),
        ALIAS(EnumDevices, input_enum_devices, 5), ALIAS(GetDeviceStatus, input_device_status, 2),
        ALIAS(RunControlPanel, input_control_panel, 3), ALIAS(Initialize, input_initialize, 3),
        ALIAS(FindDevice, input_find_device, 4), ALIAS(EnumDevicesBySemantics, input_enum_semantics, 6),
        ALIAS(ConfigureDevices, input_configure_devices, 5)
    };
    static const xp_win_api joy_methods[] = {
        ALIAS(Acquire, joy_acquire, 1), ALIAS(Unacquire, joy_unacquire, 1),
        ALIAS(SetCooperativeLevel, joy_noop, 3), ALIAS(SendNotify, joy_noop, 1),
        ALIAS(EnumTypes, joy_enum_types, 3), ALIAS(GetTypeInfo, joy_get_type_info, 4),
        ALIAS(SetTypeInfo, joy_set_type_info, 5), ALIAS(DeleteType, joy_update_config, 2),
        ALIAS(GetConfig, joy_get_config, 4), ALIAS(SetConfig, joy_update_config, 4),
        ALIAS(DeleteConfig, joy_update_config, 2), ALIAS(GetUserValues, joy_get_user_values, 3),
        ALIAS(SetUserValues, joy_update_config, 3), ALIAS(AddNewHardware, joy_add_hardware, 3),
        ALIAS(OpenTypeKey, joy_open_type_key, 4), ALIAS(OpenAppStatusKey, joy_open_app_status_key, 2)
    };
    _Static_assert(sizeof input_methods / sizeof *input_methods == sizeof input_vtable / sizeof *input_vtable,
                   "IDirectInput8 vtable");
    _Static_assert(3 + sizeof joy_methods / sizeof *joy_methods == sizeof joy_vtable / sizeof *joy_vtable,
                   "IDirectInputJoyConfig8 vtable");
    for (unsigned i = 0; i < sizeof input_methods / sizeof *input_methods; ++i)
        input_vtable[i] = xp_host(input_methods[i].name, input_methods[i].fn, NULL, input_methods[i].nargs, XP_STDCALL);
    memcpy(joy_vtable, input_vtable, 3 * sizeof *input_vtable);
    for (unsigned i = 0; i < sizeof joy_methods / sizeof *joy_methods; ++i)
        joy_vtable[3 + i] = xp_host(joy_methods[i].name, joy_methods[i].fn, NULL, joy_methods[i].nargs, XP_STDCALL);
}

FN(DirectInput8Create) {
    if (!P(3)) return E_POINTER;
    uint32_t* out = P(3);
    *out = 0;
    if (!P(2)) return E_POINTER;
    int iid = input_iid(P(2));
    if (iid != INPUT_ANSI && iid != INPUT_WIDE) return E_NOINTERFACE;
    if (P(4)) return DIERR_NOAGGREGATION;
    uint32_t status = input_version(A(0), A(1));
    if (status) return status;
    direct_input* input = malloc(sizeof *input);
    if (!input) return E_OUTOFMEMORY;
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, init_input_vtables);
    *input = (direct_input){.interfaces = {{input_vtable, input}, {input_vtable, input}, {joy_vtable, input}}, .refs = 1};
    *out = GUEST(&input->interfaces[iid]);
    return 0;
}

xp_win_api xp_dinput_api[] = {API(DirectInput8Create, 5), END};
