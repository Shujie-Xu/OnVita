#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#define COBJMACROS
#include <windows.h>
#include <dinput.h>
#include <xinput.h>

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

typedef HRESULT (WINAPI *create_input)(HINSTANCE, DWORD, REFIID, void**, IUnknown*);
typedef DWORD (WINAPI *get_state)(DWORD, XINPUT_STATE*);
typedef DWORD (WINAPI *set_state)(DWORD, XINPUT_VIBRATION*);
typedef DWORD (WINAPI *get_caps)(DWORD, DWORD, XINPUT_CAPABILITIES*);
typedef void (WINAPI *enable_pad)(BOOL);
typedef DWORD (WINAPI *get_key)(DWORD, DWORD, XINPUT_KEYSTROKE*);
typedef DWORD (WINAPI *get_battery)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);
typedef DWORD (WINAPI *get_dsound)(DWORD, GUID*, GUID*);
typedef DWORD (WINAPI *get_audio)(DWORD, WCHAR*, UINT*, WCHAR*, UINT*);

static BOOL CALLBACK enum_a(const DIDEVICEINSTANCEA* device, void* context) {
    (void)device;
    ++*(int*)context;
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK enum_w(const DIDEVICEINSTANCEW* device, void* context) {
    (void)device;
    ++*(int*)context;
    return DIENUM_CONTINUE;
}

static BOOL CALLBACK enum_semantics(const DIDEVICEINSTANCEW* info, IDirectInputDevice8W* device,
                                   DWORD flags, DWORD remaining, void* context) {
    (void)device; (void)flags; (void)remaining;
    return enum_w(info, context);
}

static int test_direct_input(void) {
    HMODULE dll = LoadLibraryA("dinput8.dll");
    CHECK(dll && GetModuleHandleW(L"DINPUT8.DLL") == dll);
    create_input create = (create_input)GetProcAddress(dll, "DirectInput8Create");
    CHECK(create);
    HINSTANCE instance = GetModuleHandleA(NULL);
    IDirectInput8A* ansi = NULL;
    IDirectInput8W* wide = NULL;
    IUnknown *unknown = NULL, *other = NULL;
    CHECK(create(instance, DIRECTINPUT_VERSION, &IID_IDirectInput8A, (void**)&ansi, NULL) == DI_OK && ansi);
    CHECK(ansi->lpVtbl->QueryInterface(ansi, &IID_IDirectInput8W, (void**)&wide) == S_OK && wide);
    CHECK(ansi->lpVtbl->QueryInterface(ansi, &IID_IUnknown, (void**)&unknown) == S_OK);
    CHECK(wide->lpVtbl->QueryInterface(wide, &IID_IUnknown, (void**)&other) == S_OK && unknown == other);
    CHECK(IUnknown_Release(other) == 3 && IUnknown_Release(unknown) == 2);
    CHECK(wide->lpVtbl->AddRef(wide) == 3 && wide->lpVtbl->Release(wide) == 2);
    void* unsupported = ansi;
    CHECK(ansi->lpVtbl->QueryInterface(ansi, &GUID_SysMouse, &unsupported) == E_NOINTERFACE && !unsupported);
    int devices = 0;
    CHECK(ansi->lpVtbl->EnumDevices(ansi, DI8DEVCLASS_ALL, enum_a, &devices, DIEDFL_ATTACHEDONLY) == DI_OK);
    CHECK(wide->lpVtbl->EnumDevices(wide, DI8DEVCLASS_GAMECTRL, enum_w, &devices, 0) == DI_OK && !devices);
    IDirectInputDevice8W* device = (void*)wide;
    CHECK(wide->lpVtbl->CreateDevice(wide, &GUID_SysMouse, &device, NULL) == DIERR_DEVICENOTREG && !device);
    CHECK(wide->lpVtbl->GetDeviceStatus(wide, &GUID_SysMouse) == DIERR_DEVICENOTREG);
    GUID found;
    CHECK(wide->lpVtbl->FindDevice(wide, &GUID_SysMouse, L"Mouse", &found) == DIERR_NOTFOUND);
    CHECK(wide->lpVtbl->Initialize(wide, instance, DIRECTINPUT_VERSION) == DI_OK);
    CHECK(wide->lpVtbl->RunControlPanel(wide, NULL, 0) == DIERR_UNSUPPORTED);
    DIACTIONFORMATW format = {.dwSize = sizeof format};
    CHECK(wide->lpVtbl->EnumDevicesBySemantics(wide, NULL, &format, enum_semantics, &devices, 0) == DI_OK && !devices);
    CHECK(wide->lpVtbl->ConfigureDevices(wide, NULL, NULL, 0, NULL) == DIERR_UNSUPPORTED);
    CHECK(wide->lpVtbl->Release(wide) == 1 && ansi->lpVtbl->Release(ansi) == 0);
    CHECK(create(instance, DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void**)&wide, NULL) == DI_OK && wide);
    CHECK(wide->lpVtbl->Release(wide) == 0 && FreeLibrary(dll));
    return 0;
}

static int test_xinput(XINPUT_STATE* host_pad) {
    int connected = host_pad != NULL;
    static const char* dlls[] = {"xinput1_1.dll", "xinput1_2.dll", "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll"};
    DWORD packet_number = 19;
    for (unsigned i = 0; i < sizeof dlls / sizeof *dlls; ++i) {
        HMODULE dll = LoadLibraryA(dlls[i]);
        CHECK(dll && GetModuleHandleA(dlls[i]) == dll);
        get_state read = (get_state)GetProcAddress(dll, "XInputGetState");
        set_state set = (set_state)GetProcAddress(dll, "XInputSetState");
        get_caps caps = (get_caps)GetProcAddress(dll, "XInputGetCapabilities");
        enable_pad enable = (enable_pad)GetProcAddress(dll, "XInputEnable");
        get_key key = (get_key)GetProcAddress(dll, "XInputGetKeystroke");
        get_battery battery = (get_battery)GetProcAddress(dll, "XInputGetBatteryInformation");
        get_dsound dsound = (get_dsound)GetProcAddress(dll, "XInputGetDSoundAudioDeviceGuids");
        get_audio audio = (get_audio)GetProcAddress(dll, "XInputGetAudioDeviceIds");
        CHECK(read && set && caps);
        CHECK(!!enable == (i != 4) && !!dsound == (i != 3) && !!audio == (i == 3));
        CHECK(!!key == (i == 2 || i == 3) && !!battery == !!key);
        CHECK(!GetProcAddress(dll, "XInputMissing") && GetLastError() == ERROR_PROC_NOT_FOUND);
        XINPUT_STATE state;
        XINPUT_VIBRATION motors = {100, 200};
        XINPUT_CAPABILITIES info;
        SetLastError(123);
        CHECK(read(1, &state) == ERROR_DEVICE_NOT_CONNECTED && GetLastError() == 123);
        if (!connected) {
            CHECK(read(0, &state) == ERROR_DEVICE_NOT_CONNECTED);
            CHECK(set(0, &motors) == ERROR_DEVICE_NOT_CONNECTED);
            CHECK(caps(0, XINPUT_FLAG_GAMEPAD, &info) == ERROR_DEVICE_NOT_CONNECTED);
        } else {
            CHECK(read(0, &state) == ERROR_SUCCESS && state.dwPacketNumber == packet_number);
            CHECK(state.Gamepad.wButtons == host_pad->Gamepad.wButtons && state.Gamepad.sThumbLX == 12345);
            CHECK(state.Gamepad.sThumbRY == -321 && !state.Gamepad.bLeftTrigger);
            CHECK(caps(0, XINPUT_FLAG_GAMEPAD, &info) == ERROR_SUCCESS);
            CHECK(info.Type == XINPUT_DEVTYPE_GAMEPAD && info.SubType == XINPUT_DEVSUBTYPE_GAMEPAD);
            CHECK((info.Flags & XINPUT_CAPS_FFB_SUPPORTED) && info.Vibration.wLeftMotorSpeed == 65535);
            CHECK((WORD)info.Gamepad.sThumbLX == 0xffff && info.Gamepad.bLeftTrigger == 255);
        }
        if (i == 2 && connected) {
            XINPUT_KEYSTROKE stroke;
            CHECK(key(XUSER_INDEX_ANY, 0, &stroke) == ERROR_SUCCESS && stroke.VirtualKey == VK_PAD_A);
            CHECK(stroke.Flags == XINPUT_KEYSTROKE_KEYDOWN && stroke.UserIndex == 0);
            CHECK(key(0, 0, &stroke) == ERROR_SUCCESS && stroke.VirtualKey == VK_PAD_LTHUMB_RIGHT);
            CHECK(key(0, 0, &stroke) == ERROR_EMPTY);
            CHECK(set(0, &motors) == ERROR_SUCCESS);
            enable(FALSE);
            CHECK(read(0, &state) == ERROR_SUCCESS && !state.Gamepad.wButtons && !state.Gamepad.sThumbLX);
            CHECK(state.dwPacketNumber != packet_number);
            DWORD disabled_packet = state.dwPacketNumber;
            host_pad->Gamepad.wButtons = 0;
            ++host_pad->dwPacketNumber;
            CHECK(read(0, &state) == ERROR_SUCCESS && state.dwPacketNumber == disabled_packet);
            CHECK(key(0, 0, &stroke) == ERROR_EMPTY);
            XINPUT_VIBRATION queued = {300, 400};
            CHECK(set(0, &queued) == ERROR_SUCCESS);
            enable(TRUE);
            CHECK(key(0, 0, &stroke) == ERROR_SUCCESS && stroke.VirtualKey == VK_PAD_A);
            CHECK(stroke.Flags == XINPUT_KEYSTROKE_KEYUP);
            CHECK(read(0, &state) == ERROR_SUCCESS && !state.Gamepad.wButtons && state.Gamepad.sThumbLX == 12345);
            CHECK(state.dwPacketNumber != disabled_packet);
            packet_number = state.dwPacketNumber;
        }
        DWORD expected = connected ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
        if (battery) {
            XINPUT_BATTERY_INFORMATION power;
            CHECK(battery(0, BATTERY_DEVTYPE_GAMEPAD, &power) == expected);
            CHECK(!connected || power.BatteryType == BATTERY_TYPE_WIRED);
        }
        if (dsound) {
            GUID render = GUID_SysMouse, capture = GUID_SysMouse;
            CHECK(dsound(0, &render, &capture) == expected);
            CHECK(!connected || (IsEqualGUID(&render, &GUID_NULL) && IsEqualGUID(&capture, &GUID_NULL)));
        }
        if (audio) {
            WCHAR render[8] = L"audio";
            UINT render_count = 8, capture_count = 0;
            CHECK(audio(0, render, &render_count, NULL, &capture_count) == expected);
            CHECK(!connected || (!render[0] && !render_count && !capture_count));
        }
        CHECK(FreeLibrary(dll));
    }
    return 0;
}

__declspec(dllexport) int xp_input(XINPUT_STATE* host_pad) {
    CHECK(!LoadLibraryA("wintrust.dll") && GetLastError() == ERROR_MOD_NOT_FOUND);
    CHECK(!GetModuleHandleW(L"wintrust.dll") && GetLastError() == ERROR_MOD_NOT_FOUND);
    CHECK(!GetProcAddress(NULL, "WinVerifyTrust") && GetLastError() == ERROR_INVALID_HANDLE);
    int line = test_direct_input();
    return line ? line : test_xinput(host_pad);
}
