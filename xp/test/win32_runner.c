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

static int run_locales(void) {
    static const struct { uint16_t langid; const char* language; } locales[] = {
        {0x0411, "Japanese"}, {0x0409, "English"}, {0x040c, "French"},
        {0x0c0a, "Spanish"}, {0x0407, "German"}, {0x0410, "Italian"},
        {0x0413, "Dutch"}, {0x0816, "Portuguese"}, {0x0419, "Russian"},
        {0x0412, "Korean"}, {0x0404, "Chinese"}, {0x0804, "Chinese"},
        {0x040b, "Finnish"}, {0x041d, "Swedish"}, {0x0406, "Danish"},
        {0x0414, "Norwegian"}, {0x0415, "Polish"}, {0x0416, "Portuguese"},
        {0x0809, "English"}, {0x041f, "Turkish"},
    };
    static const char* defaults[] = {
        "GetUserDefaultLCID", "GetSystemDefaultLCID", "GetUserDefaultLangID",
        "GetSystemDefaultLangID", "GetUserDefaultUILanguage", "GetSystemDefaultUILanguage",
        "GetThreadLocale",
    };
    uint32_t result;
    char text[128];
    uint16_t wide[128];
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "locale check failed at %d: %s\n", __LINE__, #x); return 0; } } while (0)
#define CALL(name, ...) xp_call(xp_win32("kernel32.dll", name), &result, __VA_ARGS__)
#define PTR(p) ((uint32_t)(uintptr_t)(p))
    CHECK(CALL("GetUserDefaultUILanguage", 0) && result == 0x0409);
    for (unsigned i = 0; i < sizeof locales / sizeof *locales; ++i) {
        xp_set_default_langid(locales[i].langid);
        for (unsigned j = 0; j < sizeof defaults / sizeof *defaults; ++j)
            CHECK(CALL(defaults[j], 0) && result == locales[i].langid);
        for (unsigned j = 0; j < 3; ++j) {
            uint32_t lcid = j == 0 ? locales[i].langid : j == 1 ? 0x400 : 0x800;
            unsigned length = strlen(locales[i].language) + 1;
            CHECK(CALL("GetLocaleInfoA", 4, lcid, 0x1001, 0, 0) && result == length);
            CHECK(CALL("GetLocaleInfoA", 4, lcid, 0x1001, PTR(text), sizeof text) && result == length);
            CHECK(!strcmp(text, locales[i].language));
            CHECK(CALL("GetLocaleInfoW", 4, lcid, 0x1001, 0, 0) && result == length);
            CHECK(CALL("GetLocaleInfoW", 4, lcid, 0x1001, PTR(wide), 128) && result == length);
            for (unsigned k = 0; k < length; ++k) CHECK(wide[k] == (unsigned char)text[k]);
        }
        CHECK(CALL("GetLocaleInfoW", 4, 0x400, 0x20000001, PTR(wide), 2) && result == 2);
        uint32_t number;
        memcpy(&number, wide, 4);
        CHECK(number == locales[i].langid);
        CHECK(CALL("GetACP", 0) && result == 1252);
        CHECK(CALL("GetOEMCP", 0) && result == 437);
    }
    xp_set_default_langid(0x0804);
    CHECK(CALL("GetLocaleInfoA", 4, 0x400, 0x1001, PTR(text), sizeof text));
    CHECK(!strcmp(text, "Chinese"));
    for (char* p = text; *p; ++p) if (*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    CHECK(!strcmp(text, "chinese"));
    printf("xp_locale default=0804 -> %s (0x1001 A/W)\n", text);
    CHECK(CALL("GetLocaleInfoW", 4, 0x400, 4, PTR(wide), 128) && wide[0] == 0x4e2d && wide[1] == 0x6587);
    CHECK(CALL("GetLocaleInfoA", 4, 0x0409, 0x1001, PTR(text), sizeof text) && !strcmp(text, "English"));
    CHECK(CALL("GetLocaleInfoA", 4, 0x0411, 0x15, PTR(text), sizeof text) && !strcmp(text, "JPY"));
    CHECK(CALL("GetLocaleInfoA", 4, 0x0407, 0xe, PTR(text), sizeof text) && !strcmp(text, ","));
    CHECK(CALL("GetLocaleInfoA", 4, 0x0809, 0x15, PTR(text), sizeof text) && !strcmp(text, "GBP"));
    CHECK(CALL("SetThreadLocale", 1, 0x0411) && result);
    xp_set_default_langid(0x040c);
    CHECK(CALL("GetThreadLocale", 0) && result == 0x0411);
    CHECK(CALL("GetUserDefaultUILanguage", 0) && result == 0x040c);
    CHECK(CALL("SetThreadLocale", 1, 0) && !result);
    CHECK(CALL("GetLocaleInfoA", 4, 0xdead, 0x1001, PTR(text), sizeof text) && !result);
    CHECK(CALL("GetLocaleInfoW", 4, 0x400, 0xffff, PTR(wide), 128) && !result);
    CHECK(CALL("GetLocaleInfoA", 4, 0x400, 0x1001, 0, 1) && !result);
    CHECK(CALL("GetLocaleInfoW", 4, 0x400, 0x1001, PTR(wide), -1) && !result);
    CHECK(CALL("GetLocaleInfoA", 4, 0x400, 0x1001, PTR(text), 1) && !result);
    CHECK(CALL("GetLocaleInfoW", 4, 0x400, 0x1001, PTR(wide), 1) && !result);
    xp_set_default_langid(0);
    CHECK(CALL("GetUserDefaultUILanguage", 0) && result == 0x0409);
    CHECK(CALL("SetThreadLocale", 1, 0x0409) && result);
    puts("xp_locale passed: 20 languages/defaults/explicit-LCID/thread/UTF16/size-query/errors/ACP-unchanged");
#undef PTR
#undef CALL
#undef CHECK
    return 1;
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s DLL EXPORT\n", argv[0]);
        return 1;
    }
    xp_init();
    if (!strcmp(argv[2], "xp_test") && !run_locales()) return 1;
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
