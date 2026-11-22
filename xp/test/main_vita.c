// Stand-in for krkr.bin: runs the interpreter benchmark, writes the result, returns to the launcher.
#include "xp.h"
#include <stdio.h>
#include <psp2/appmgr.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

unsigned int _newlib_heap_size_user = 48 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;
int xp_bench(char* out, size_t size);

int main(void) {
    static char text[2048];
    sceIoMkdir("ux0:data/krkrvita", 0777);
    FILE* f = fopen("ux0:data/krkrvita/x86bench.txt", "w");
    if (f) { fputs("started\n", f); fflush(f); }
    xp_init();
    int ok = xp_bench(text, sizeof text);
    if (f) { fputs(text, f); fputs(ok ? "done\n" : "failed\n", f); fclose(f); }
    sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
    sceKernelExitProcess(0);
    return 0;
}
