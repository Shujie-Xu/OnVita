#include "xp.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    xp_xinput_state state;
    uint16_t motors[4][2];
    unsigned calls;
} input_fixture;

static int read_pad(void* user, xp_xinput_state* state) {
    *state = ((input_fixture*)user)->state;
    return 1;
}

static void vibrate_pad(void* user, uint16_t left, uint16_t right) {
    input_fixture* fixture = user;
    unsigned i = fixture->calls++;
    if (i < sizeof fixture->motors / sizeof fixture->motors[0]) {
        fixture->motors[i][0] = left;
        fixture->motors[i][1] = right;
    }
}

static int run_input(uint32_t entry, uint32_t* result) {
    if (!xp_call(entry, result, 1, 0u) || *result) return 0;
    input_fixture fixture = {
        .state = {.packet_number = 19, .gamepad = {.buttons = 0x1000, .left_x = 12345, .right_y = -321}}
    };
    xp_set_xinput(read_pad, vibrate_pad, &fixture);
    int ok = xp_call(entry, result, 1, (uint32_t)(uintptr_t)&fixture.state) && !*result;
    xp_set_xinput(NULL, NULL, NULL);
    const uint16_t expected[][2] = {{100, 200}, {0, 0}, {300, 400}, {0, 0}};
    if (ok && (fixture.calls != 4 || memcmp(expected, fixture.motors, sizeof expected))) {
        fprintf(stderr, "unexpected XInput vibration sequence (%u calls)\n", fixture.calls);
        return 0;
    }
    return ok;
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s DLL EXPORT\n", argv[0]);
        return 1;
    }
    xp_init();
    xp_module m;
    if (!xp_load_file(&m, argv[1])) {
        fprintf(stderr, "cannot load %s: %s\n", argv[1], xp_last_failure());
        return 1;
    }
    uint32_t entry = xp_export(&m, argv[2]), result = 0;
    int mt = !strcmp(argv[2], "xp_mt");
    int input = !strcmp(argv[2], "xp_input");
    int ok = entry && (input ? run_input(entry, &result) :
                       xp_call(entry, &result, mt, (uint32_t)(uintptr_t)"ABCDEFGH") && !result);
    if (!ok) {
        fprintf(stderr, "%s failed (%u): %s\n", argv[2], result, xp_last_failure());
        return 1;
    }
    if (!strcmp(argv[2], "xp_test")) {
        entry = xp_export(&m, "xp_missing");
        if (!entry || xp_call(entry, NULL, 0) || !strstr(xp_last_failure(), "xp_absent.dll!MissingForTest")) {
            fprintf(stderr, "missing import diagnostic: %s\n", xp_last_failure());
            return 1;
        }
    }
    printf("%s passed\n", argv[2]);
    return 0;
}
