#include "xp.h"
#include <stdio.h>
int xp_bench(char* out, size_t size);
int main(void) { char text[2048]; xp_init(); int ok = xp_bench(text, sizeof text); fputs(text, stdout); return !ok; }
