/* libtomo_va.so: the app's first native library (TomoApp.java loads it before SDL's activity loads libSDL3.so, libmain.so and
 * the 184 MB libtomodachi_game.so). The lifted code runs at fixed addresses: the game's image at 0x7100000000 and the SDK's
 * at 0x7500000000 are written into it, the import and host function placeholders (0x7300000000, 0x7400000000) only into the
 * runtime. A phone with a 39-bit address space (top 0x7fffffffff) puts its libraries just below the top, across those
 * addresses, so they are reserved here (no access, no memory) while still free; VirtualAlloc (runtime/plat_posix.c) maps
 * over the reservations. The placeholder areas move elsewhere when their address is taken. Passed on in the environment:
 *   TOMO_VA_RESERVED  lo-hi,... (hex): the reservations VirtualAlloc may map over
 *   TOMO_VA_IMPORT, TOMO_VA_HOSTFN (hex): where the placeholder areas are
 *   TOMO_VA_FAIL      a range of the lifted code that was in use: the game cannot start
 *   TOMO_VA_REPORT    what was done (android_main.c prints it to last_run.log) */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <android/log.h>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

static char g_res[256], g_rep[6144];

static void rep(const char *fmt, ...) {
    va_list ap;
    size_t n = strlen(g_rep);
    va_start(ap, fmt);
    vsnprintf(g_rep + n, sizeof g_rep - n, fmt, ap);
    va_end(ap);
    __android_log_print(ANDROID_LOG_INFO, "tomo_va", "%s", g_rep + n);
}
static void maps_around(uint64_t lo, uint64_t hi) {     /* lines within 256 MB of [lo, hi); '*' = overlaps it */
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    int shown = 0;
    uint64_t wlo = lo > 0x10000000 ? lo - 0x10000000 : 0, whi = hi + 0x10000000;
    while (f && shown < 30 && fgets(line, sizeof line, f)) {
        unsigned long long a, b;
        if (sscanf(line, "%llx-%llx", &a, &b) == 2 && b > wlo && a < whi) { rep("  %c %s", a < hi && b > lo ? '*' : ' ', line); shown++; }
    }
    if (f) fclose(f);
}
static uint64_t top_of_maps(void) {
    FILE *f = fopen("/proc/self/maps", "r");
    char line[512];
    unsigned long long a, b, top = 0;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, "%llx-%llx", &a, &b) == 2 && b > top && b < 0xffff000000000000ULL) top = b;
    if (f) fclose(f);
    return top;
}
static int try_at(uint64_t a, uint64_t n) {
    void *p = mmap((void *)(uintptr_t)a, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return 0;
    if ((uint64_t)(uintptr_t)p != a) { munmap(p, n); errno = EEXIST; return 0; }    /* (a kernel before 4.17 takes it as a hint) */
    return 1;
}
/* [want, want + size), or at least min bytes of it; movable: anywhere (64 KB aligned) when want is taken. 0 = nothing reserved. */
static uint64_t reserve(const char *what, uint64_t want, uint64_t size, uint64_t min, int movable) {
    uint64_t got = 0, n = size;
    if (try_at(want, size) || (min < size && try_at(want, n = min))) got = want;
    else {
        rep("va: the %s range 0x%llx..0x%llx is in use (%s); /proc/self/maps around it:\n", what, (unsigned long long)want, (unsigned long long)(want + min), strerror(errno));
        maps_around(want, want + min);
        n = size;
        void *p = movable ? mmap(NULL, size + 0x10000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) : MAP_FAILED;
        if (p != MAP_FAILED) got = ((uint64_t)(uintptr_t)p + 0xffff) & ~0xffffULL;
    }
    if (!got) { rep("va: the %s range was NOT reserved\n", what); return 0; }
    size_t l = strlen(g_res);
    snprintf(g_res + l, sizeof g_res - l, "%s%llx-%llx", l ? "," : "", (unsigned long long)got, (unsigned long long)(got + n));
    rep("va: %s: 0x%llx..0x%llx reserved\n", what, (unsigned long long)got, (unsigned long long)(got + n));
    return got;
}
__attribute__((constructor)) static void va_reserve(void) {
    char v[24];
    rep("va: page size %ld, highest mapping ends at 0x%llx (0x7fffffffff or below: a 39-bit address space)\n", sysconf(_SC_PAGESIZE), (unsigned long long)top_of_maps());
    uint64_t g = reserve("guest image", 0x7100000000ULL, 0x10000000ULL, 0x7500000ULL, 0);      /* hostrt.c IMAGE_SIZE; 256 MB: nvn_vk_m4.c cont_find */
    uint64_t s = reserve("SDK image", 0x7500000000ULL, 0xcfb000ULL, 0xcfb000ULL, 0);           /* sdklift.h SDK_BASE, SDK_IMAGE_SIZE */
    uint64_t i = reserve("import placeholder", 0x7300000000ULL, 0x400000ULL, 0x400000ULL, 1);   /* hostrt.h IMPORT_BASE (810 * 256 bytes used) */
    uint64_t h = reserve("host function placeholder", 0x7400000000ULL, 0x100000ULL, 0x100000ULL, 1);   /* hostrt.c MAX_HOSTFN * 16 */
    if (i) { snprintf(v, sizeof v, "%llx", (unsigned long long)i); setenv("TOMO_VA_IMPORT", v, 1); }
    if (h) { snprintf(v, sizeof v, "%llx", (unsigned long long)h); setenv("TOMO_VA_HOSTFN", v, 1); }
    if (!g || !s) setenv("TOMO_VA_FAIL", !g ? "0x7100000000" : "0x7500000000", 1);
    setenv("TOMO_VA_RESERVED", g_res, 1);
    setenv("TOMO_VA_REPORT", g_rep, 1);
}
