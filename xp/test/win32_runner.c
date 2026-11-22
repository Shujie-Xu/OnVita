#include "xp.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s DLL {xp_test|xp_static|xp_mt}\n", argv[0]);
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
    if (!entry || !xp_call(entry, &result, mt, (uint32_t)(uintptr_t)"ABCDEFGH") || result) {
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
