/*
 * ln2couch_aud.dll — LN2Couch: audio-volume occlusion for TWO heroes.
 * The game (Helios/Wwise) muffles a sound (RTPC on the emitter, exe+0x104AB90 for AkComponent) when the emitter's
 * AkAudioVolume (weak ptr comp+0x474) differs from the ONE "active" volume FAkAudioDevice+0x3F0. The function reads the
 * active volume with FWeakObjectPtr::Get (exe+0x169FAC0) at exe+0x104AC20 (emitter in r14). We redirect that call to
 * pick(): if the emitter's own volume equals the volume of hero 2 ("B", given by Lua), the emitter
 * gets B as "active" — not muffled; otherwise the game's active volume. When B is "outside" (0) and the emitter is
 * outside too, it is not muffled either. Everything else is the game's own code.
 * Second call site: exe+0x104A2BF (in exe+0x104A2B0, the per-listener choice of the active volume, rbx = listener
 * component) calls FAkAudioDevice::Get (exe+0x1034AB0); for the listener given by "skip <hex>" we return 0 and the
 * function exits — hero 2's listener hears (its listener flag +0x2F0 stays set) but does not choose the active volume.
 * Lua: package.loadlib(DLL, "ln2_aud")(); request native/aud_req.txt: "hook" | "unhook" | "b <hex> <on 0/1>" | "skip <hex>"
 * response native/aud_out.txt.
 * Build: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_aud.dll ln2couch_aud.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define OUT_PATH "ue4ss/Mods/LN2Couch/native/aud_out.txt"
#define REQ_PATH "ue4ss/Mods/LN2Couch/native/aud_req.txt"
typedef void *(*WeakGetFn)(void *);
static WeakGetFn g_get = 0;
static void *g_B = 0;
static volatile int g_on = 0;
static unsigned char *g_tramp = 0;
static unsigned char g_orig[2][5];
static int g_hooked = 0;
static long long g_hits = 0, g_toB = 0;
#define NS 2
static const uint32_t SITE[NS] = {0x104AC20, 0x104A2BF};
static const uint32_t TARGET[NS] = {0x169FAC0, 0x1034AB0};
static const uint32_t VOLOFF[1] = {0x474};
typedef void *(*DevGetFn)(void);
static DevGetFn g_dev = 0;
static void *g_skip = 0;
static long long g_skipped = 0;
void *__cdecl aud_pick(void *activeWeak, unsigned char *comp, int site)
{
    void *A = g_get(activeWeak);
    if (!g_on || !comp) return A;
    g_hits++;
    void *E = g_get(comp + VOLOFF[site]);
    if (E == A) return A;
    if (E == g_B) { g_toB++; return g_B; }
    return A;
}
void *__cdecl aud_dev(void *listener)
{
    if (g_skip && listener == g_skip) { g_skipped++; return 0; }
    return g_dev();
}
/* stub0: instead of WeakGet, the emitter AkComponent is in r14; stub1: instead of FAkAudioDevice::Get, listener in rbx */
__asm__(
    ".globl aud_stub0\n aud_stub0:\n mov %r14, %rdx\n xor %r8d, %r8d\n jmp aud_pick\n"
    ".globl aud_stub1\n aud_stub1:\n mov %rbx, %rcx\n jmp aud_dev\n");
extern void aud_stub0(void);
extern void aud_stub1(void);
static unsigned char *alloc_near(unsigned char *base)
{
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t g = si.dwAllocationGranularity;
    for (uintptr_t d = 0x1000000; d < 0x70000000; d += g * 16) {
        unsigned char *p = (unsigned char *)VirtualAlloc((void *)(((uintptr_t)base - d) & ~(g - 1)), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
        p = (unsigned char *)VirtualAlloc((void *)(((uintptr_t)base + 0x6000000 + d) & ~(g - 1)), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return 0;
}
static int patch5(unsigned char *at, const unsigned char *bytes)
{
    DWORD old;
    if (!VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, 5);
    VirtualProtect(at, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    return 1;
}
__declspec(dllexport) int ln2_aud(void *L)
{
    (void)L;
    FILE *out = fopen(OUT_PATH, "w");
    if (!out) return 0;
    FILE *rq = fopen(REQ_PATH, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    char cmd[16] = {0}; unsigned long long b = 0; int on = 0;
    int n = fscanf(rq, "%15s %llx %d", cmd, &b, &on);
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    g_get = (WeakGetFn)(base + 0x169FAC0);
    g_dev = (DevGetFn)(base + 0x1034AB0);
    if (n >= 1 && !strcmp(cmd, "hook")) {
        if (g_hooked) { fprintf(out, "OK уже\n"); fclose(out); return 0; }
        static const unsigned char GET_SIG[16] = {0x44,0x8b,0x41,0x04,0x45,0x85,0xc0,0x74,0x4e,0x8b,0x01,0x85,0xc0,0x78,0x48,0x3b};
        if (memcmp(base + 0x169FAC0, GET_SIG, 16)) { fprintf(out, "ERR не та версия игры (get)\n"); fclose(out); return 0; }
        for (int i = 0; i < NS; i++) {
            unsigned char *at = base + SITE[i];
            int32_t rel = *(int32_t *)(at + 1);
            if (at[0] != 0xE8 || at + 5 + rel != base + TARGET[i]) { fprintf(out, "ERR не та версия игры (место %d)\n", i); fclose(out); return 0; }
        }
        if (!g_tramp) g_tramp = alloc_near(base);
        if (!g_tramp) { fprintf(out, "ERR нет памяти рядом с игрой\n"); fclose(out); return 0; }
        void *stubs[NS] = {(void *)aud_stub0, (void *)aud_stub1};
        for (int i = 0; i < NS; i++) {
            unsigned char *t = g_tramp + i * 16;
            t[0] = 0xFF; t[1] = 0x25; *(int32_t *)(t + 2) = 0; *(void **)(t + 6) = stubs[i];
        }
        FlushInstructionCache(GetCurrentProcess(), g_tramp, 64);
        for (int i = 0; i < NS; i++) {
            unsigned char *at = base + SITE[i];
            int64_t rel = (int64_t)((g_tramp + i * 16) - (at + 5));
            if (rel > 0x7fffffffLL || rel < -0x80000000LL) { fprintf(out, "ERR далеко\n"); fclose(out); return 0; }
            memcpy(g_orig[i], at, 5);
        }
        for (int i = 0; i < NS; i++) {
            unsigned char *at = base + SITE[i];
            unsigned char nb[5]; nb[0] = 0xE8; *(int32_t *)(nb + 1) = (int32_t)((g_tramp + i * 16) - (at + 5));
            if (!patch5(at, nb)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
        }
        g_hooked = 1;
        fprintf(out, "OK hook\n");
    } else if (n >= 1 && !strcmp(cmd, "unhook")) {
        if (g_hooked) for (int i = 0; i < NS; i++) patch5(base + SITE[i], g_orig[i]);
        g_hooked = 0; g_on = 0;
        fprintf(out, "OK unhook\n");
    } else if (n >= 3 && !strcmp(cmd, "b")) {
        g_B = (void *)(uintptr_t)b; g_on = on ? 1 : 0;
        fprintf(out, "OK b %llx on %d hits %lld toB %lld\n", b, g_on, g_hits, g_toB);
    } else if (n >= 2 && !strcmp(cmd, "skip")) {
        g_skip = (void *)(uintptr_t)b;
        fprintf(out, "OK skip %llx skipped %lld\n", b, g_skipped);
    } else fprintf(out, "ERR команда\n");
    fclose(out);
    return 0;
}
