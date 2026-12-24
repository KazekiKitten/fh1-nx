// FH1-nx: libuam2rt (the Switch 2's shader compiler, an AArch64 library) as a bare program that ampere_shaders.py runs
// in a CPU emulator on the PC. There is no operating system here: the host gives a stack, a heap and a request block,
// and answers the few services newlib needs with "nothing there".
//
// The host relocates nothing (the program is linked at a fixed address), enters at emu_start once, then calls
// emu_compile for each shader; both return to an address the host stops at.
#include <errno.h>
#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <uam2rt.h>

// Filled in by the host before each call.
struct Request {
    const char* glsl;
    int64_t stage;
    void* image;      // out: the DKSH, NULL on failure
    uint64_t size;
    char* log;        // out: the compiler's messages or NULL
    Uam2rtInfo info;  // out
};
struct Request emu_request;
char emu_nak_debug[64];

extern char __tls_start[], __tls_end[], __tdata_lma[], __tdata_lma_end[];
extern void (*__preinit_array_start[])(void), (*__preinit_array_end[])(void);
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);

static char g_heap[768u << 20] __attribute__((aligned(4096), section(".bss.heap")));
static char* g_brk = g_heap;
static char g_tls[1 << 20] __attribute__((aligned(4096)));
static struct _reent g_reent;

// Text for the host: it watches the store to emu_console.
volatile const char* emu_console;
volatile uint64_t emu_console_size;
static void console(const char* text, size_t size) {
    emu_console_size = size;
    emu_console = text;
}

__attribute__((noreturn)) void emu_fail(const char* why) {
    console(why, strlen(why));
    for (;;) __asm__ volatile("brk #0x77");
}

// AArch64 TLS, variant 1: a 16-byte block, then the image (local-exec offsets count from the block).
void* __aarch64_read_tp(void) {
    void* tp;
    __asm__("mrs %0, tpidr_el0" : "=r"(tp));
    return tp;
}
struct _reent* __getreent(void) { return &g_reent; }
struct _reent* __syscall_getreent(void) { return &g_reent; }

void* _sbrk_r(struct _reent* r, ptrdiff_t n) {
    char* old = g_brk;
    if (n > g_heap + sizeof(g_heap) - g_brk) {
        r->_errno = ENOMEM;
        return (void*)-1;
    }
    g_brk += n;
    return old;
}
ssize_t _write_r(struct _reent* r, int fd, const void* p, size_t n) {
    (void)r; (void)fd;
    console((const char*)p, n);
    return (ssize_t)n;
}
void _exit(int code) { (void)code; emu_fail("exit() called"); }
void abort(void) { emu_fail("abort() called"); }

uint64_t emu_heap_used(void) { return (uint64_t)(g_brk - g_heap); }

void emu_start(void) {
    memcpy(g_tls + 16, __tdata_lma, (size_t)(__tdata_lma_end - __tdata_lma));
    __asm__ volatile("msr tpidr_el0, %0" ::"r"(g_tls));
    _REENT_INIT_PTR(&g_reent);
    for (void (**f)(void) = __preinit_array_start; f < __preinit_array_end; ++f) (*f)();
    for (void (**f)(void) = __init_array_start; f < __init_array_end; ++f) (*f)();
    if (emu_nak_debug[0]) setenv("NAK_DEBUG", emu_nak_debug, 1);
    if (!uam2rtInitialize()) emu_fail("uam2rtInitialize failed");
}

void emu_compile(void) {
    if (emu_request.image) uam2rtFree(emu_request.image);
    if (emu_request.log) uam2rtFree(emu_request.log);
    emu_request.image = NULL;
    emu_request.log = NULL;
    size_t size = 0;
    emu_request.image = uam2rtCompileGlsl(emu_request.glsl, (int)emu_request.stage, &size, &emu_request.log, &emu_request.info);
    emu_request.size = size;
}

const char* emu_version(void) { return uam2rtVersion(); }

// The two Horizon system calls the library makes: a panic's text, and the core count its thread pool never needs here.
int svcOutputDebugString(const char* text, uint64_t size) { console(text, size); return 0; }
int svcGetInfo(uint64_t* out, uint32_t type, uint32_t handle, uint64_t sub) {
    (void)type; (void)handle; (void)sub;
    *out = 1;
    return 0;
}
