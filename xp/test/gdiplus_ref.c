#include "gdiplus_digest.h"
#include <windows.h>
unsigned WINAPI scene_count(void);
const char* WINAPI scene_name(unsigned);
int WINAPI scene(unsigned, uint32_t*, int, int, int);

int main(void) {
    uint32_t pixels[GD_SIZE * GD_SIZE];
    puts("# Recorded with Windows GDI+; probes tolerance 2, block means tolerance 4.");
    for (unsigned i = 0; i < scene_count(); ++i) {
        int result = scene(i, pixels, GD_SIZE, GD_SIZE, GD_SIZE * 4);
        if (result) {
            fprintf(stderr, "%s failed at line %d\n", scene_name(i), result);
            return 1;
        }
        gd_digest(stdout, scene_name(i), pixels);
    }
    return 0;
}
