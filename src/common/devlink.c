// Device side of psv.py: a one-thread HTTP server inside the launcher and the Kirikiri engine for
// what no plugin can see from outside the process. It only uses system calls and its own buffer, so it
// keeps answering while the game hangs.
#include "devlink.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/display.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/sysmodule.h>

#define MARKER "ux0:data/OnVita/devlink"
#define PORT 1339
#define NET_MEMORY (1024 * 1024)
#define BUFFER 4096

static int argc_;
static char **argv_;
static char *buffer;

static int send_all(int s, const void *data, int size)
{
    for (int sent = 0; sent < size;) {
        int n = sceNetSend(s, (const char *)data + sent, size - sent, 0);
        if (n <= 0) return -1;
        sent += n;
    }
    return 0;
}

static int head(int s, int code, int length)
{
    char text[80];
    int n = snprintf(text, sizeof text, "HTTP/1.0 %d %s\r\nContent-Length: %d\r\n\r\n", code, code == 200 ? "OK" : "Error", length);
    return send_all(s, text, n);
}

static void reply(int s, int code, const char *text)
{
    int n = strlen(text);
    if (head(s, code, n) == 0) send_all(s, text, n);
}

static void fail(int s, const char *what, int error)
{
    char text[96];
    snprintf(text, sizeof text, "%s: 0x%08x\n", what, error);
    reply(s, 500, text);
}

static void status(int s)
{
    SceKernelSystemSwVersion firmware = {.size = sizeof firmware};
    sceKernelGetSystemSwVersion(&firmware);
    SceKernelFreeMemorySizeInfo free_memory = {.size = sizeof free_memory};
    sceKernelGetFreeMemorySize(&free_memory);
    struct mallinfo heap = mallinfo();
    int n = snprintf(buffer, BUFFER,
        "firmware=%s\nuptime_us=%llu\nheap_used=%u\nheap_arena=%u\nfree_user=%d\nfree_cdram=%d\nfree_phycont=%d\n",
        firmware.versionString, sceKernelGetProcessTimeWide(), (unsigned)heap.uordblks, (unsigned)heap.arena,
        free_memory.size_user, free_memory.size_cdram, free_memory.size_phycont);
    for (int i = 0; i < argc_ && n < BUFFER; i++) n += snprintf(buffer + n, BUFFER - n, "argv=%s\n", argv_[i]);
    reply(s, 200, buffer);
}

static void screen(int s)
{
    SceDisplayFrameBuf frame = {.size = sizeof frame};
    int error = sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    if (error < 0 || !frame.base) return fail(s, "framebuffer", error);
    unsigned header[4] = {frame.width, frame.height, frame.pitch, frame.pixelformat};
    int pixels = frame.pitch * frame.height * 4;
    if (head(s, 200, sizeof header + pixels) == 0 && send_all(s, header, sizeof header) == 0) send_all(s, frame.base, pixels);
}

static void serve(int s)
{
    char request[1024];
    int size = 0;
    while (size < (int)sizeof request - 1) {
        int n = sceNetRecv(s, request + size, sizeof request - 1 - size, 0);
        if (n <= 0) return;
        size += n;
        request[size] = 0;
        if (strstr(request, "\r\n\r\n")) break;
    }
    if (!strncmp(request, "GET /status ", 12)) status(s);
    else if (!strncmp(request, "GET /screen ", 12)) screen(s);
    // The system then writes ux0:data/psp2core-*.psp2dmp with every thread's registers and stack.
    else if (!strncmp(request, "POST /crash ", 12)) __builtin_trap();
    else reply(s, 404, "unknown request\n");
}

static int run(SceSize size, void *argument)
{
    (void)size;
    (void)argument;
    int listener = sceNetSocket("devlink", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    SceNetSockaddrIn address = {.sin_family = SCE_NET_AF_INET, .sin_port = sceNetHtons(PORT)};
    int on = 1, timeout = 10 * 1000 * 1000;
    sceNetSetsockopt(listener, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &on, sizeof on);
    if (sceNetBind(listener, (SceNetSockaddr *)&address, sizeof address) < 0 || sceNetListen(listener, 4) < 0) return 0;
    for (;;) {
        SceNetSockaddr peer;
        unsigned peer_size = sizeof peer;
        int s = sceNetAccept(listener, &peer, &peer_size);
        if (s < 0) return 0;
        sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &timeout, sizeof timeout);
        sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &timeout, sizeof timeout);
        serve(s);
        sceNetSocketClose(s);
    }
}

void devlink_start(int argc, char **argv)
{
    SceIoStat stat;
    if (sceIoGetstat(MARKER, &stat) < 0) return;
    argc_ = argc;
    argv_ = argv;
    buffer = malloc(BUFFER);
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    SceNetInitParam net = {.memory = malloc(NET_MEMORY), .size = NET_MEMORY};
    sceNetInit(&net);
    SceUID thread = sceKernelCreateThread("devlink", run, 0x40, 0x10000, 0, 0, NULL);
    sceKernelStartThread(thread, 0, NULL);
}
