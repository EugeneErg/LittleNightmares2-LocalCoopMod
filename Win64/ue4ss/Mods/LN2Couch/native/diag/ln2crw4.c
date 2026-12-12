/*
 * ln2crw.dll — диагностика: кто пишет /FlowControl/CrouchAmountInput на доски героев.
 * Перехват входа функции игры «записать float на доску» (exe+0x10E6BB0: rcx = доска, rdx = ключ, r8 = float*).
 * Пролог «mov r11,rsp; push r14» (5 байт, без ссылок на rip) переносится в заглушку.
 * Пишется кольцо из последних записей с ключом CrouchAmountInput: кто вызвал (RVA), доска, значение, время.
 * Lua: package.loadlib(DLL, "ln2_crw")(); запрос native/crw_req.txt: hook | unhook | dump; ответ native/crw_out.txt.
 * Сборка: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2crw.dll ln2crw.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define OUTF "ue4ss/Mods/LN2Couch/native/crw_out.txt"
#define REQF "ue4ss/Mods/LN2Couch/native/crw_req.txt"
#define RVA_SETF   0x10E6BB0
#define RVA_KEY    0x5158C20
#define RVA_SNK    0x11FC800
static const unsigned char PRO2[6] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50};   /* push rbx; sub rsp,0x50 */
typedef struct { uint64_t comp; long long n; uint64_t t; } SAgg;
static SAgg g_s[32]; static volatile long g_ns = 0;          /* статический ключ CrouchAmountInput (одна из копий) */
static const unsigned char PRO[5] = {0x4C, 0x8B, 0xDC, 0x41, 0x56};   /* mov r11,rsp; push r14 */

static unsigned char *g_base = 0;
static unsigned char *g_tramp = 0;
static int g_hooked = 0;
static volatile uint64_t g_keyname = 0;   /* 8 байт ключа (+0x10) для сравнения */
typedef struct { uint64_t caller; uint64_t board; float v; uint64_t t; } Rec;
typedef struct { uint64_t caller, board, key; long long n, nz; float last; uint64_t t; } Agg;
#define NA 128
static Agg g_a[NA]; static volatile long g_na = 0;
#define NR 512
static Rec g_r[NR];
static volatile long g_n = 0;
static volatile long long g_all = 0;

void __cdecl crw_log(void *board, unsigned char *key, float *val, uint64_t ret)
{
    g_all++;
    if (!key || !val || !g_keyname) return;
    if (*(uint64_t *)(key + 0x10) != g_keyname) return;
    uint64_t c = ret - (uint64_t)g_base;
    int k; for (k = 0; k < g_na; k++) if (g_a[k].caller == c && g_a[k].board == (uint64_t)board && g_a[k].key == (uint64_t)key) break;
    if (k == g_na && g_na < NA) { g_a[k].caller = c; g_a[k].board = (uint64_t)board; g_a[k].key = (uint64_t)key; g_na++; }
    if (k < g_na) { g_a[k].n++; if (*val != 0.0f) g_a[k].nz++; g_a[k].last = *val; g_a[k].t = GetTickCount64(); }
    long i = InterlockedIncrement(&g_n) - 1;
    Rec *r = &g_r[i % NR];
    r->caller = ret - (uint64_t)g_base; r->board = (uint64_t)board; r->v = *val; r->t = GetTickCount64();
}

void __cdecl snk_log(uint64_t comp)
{
    int k; for (k = 0; k < g_ns; k++) if (g_s[k].comp == comp) break;
    if (k == g_ns && g_ns < 32) { g_s[k].comp = comp; g_ns++; }
    if (k < g_ns) { g_s[k].n++; g_s[k].t = GetTickCount64(); }
}
__asm__(
    ".globl snk_stub\n snk_stub:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %rax\n"
    " sub $0x20, %rsp\n"
    " call snk_log\n"
    " add $0x20, %rsp\n"
    " pop %rax\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " push %rbx\n"
    " sub $0x50, %rsp\n"
    " jmp *snk_cont(%rip)\n"
    ".data\n .globl snk_cont\n snk_cont: .quad 0\n .text\n");
extern void snk_stub(void);
extern uint64_t snk_cont;
static int g_hooked2 = 0;
/* заглушка: сохранить аргументы, позвать журнал, выполнить пролог, продолжить с +5 */
__asm__(
    ".globl crw_stub\n crw_stub:\n"
    " push %rcx\n push %rdx\n push %r8\n push %r9\n push %rax\n"
    " sub $0x20, %rsp\n"
    " mov 0x48(%rsp), %r9\n"
    " call crw_log\n"
    " add $0x20, %rsp\n"
    " pop %rax\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"
    " mov %rsp, %r11\n"
    " push %r14\n"
    " jmp *crw_cont(%rip)\n"
    ".data\n .globl crw_cont\n crw_cont: .quad 0\n .text\n");
extern void crw_stub(void);
extern uint64_t crw_cont;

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

__declspec(dllexport) int ln2_crw(void *L)
{
    (void)L;
    FILE *out = fopen(OUTF, "w");
    if (!out) return 0;
    char cmd[16] = {0};
    FILE *rq = fopen(REQF, "r");
    if (rq) { if (fscanf(rq, "%15s", cmd) != 1) cmd[0] = 0; fclose(rq); }
    g_base = (unsigned char *)GetModuleHandleA(NULL);
    unsigned char *f = g_base + RVA_SETF;
    if (!strcmp(cmd, "hook")) {
        if (g_hooked) { fprintf(out, "OK уже\n"); fclose(out); return 0; }
        if (memcmp(f, PRO, 5)) { fprintf(out, "ERR не та сборка: %02X %02X %02X %02X %02X\n", f[0], f[1], f[2], f[3], f[4]); fclose(out); return 0; }
        g_keyname = *(uint64_t *)(g_base + RVA_KEY + 0x10);
        if (!g_tramp) g_tramp = alloc_near(g_base);
        if (!g_tramp) { fprintf(out, "ERR нет памяти рядом\n"); fclose(out); return 0; }
        crw_cont = (uint64_t)(f + 5);
        g_tramp[0] = 0xFF; g_tramp[1] = 0x25; *(int32_t *)(g_tramp + 2) = 0; *(void **)(g_tramp + 6) = (void *)crw_stub;
        FlushInstructionCache(GetCurrentProcess(), g_tramp, 16);
        int64_t rel = (int64_t)(g_tramp - (f + 5));
        if (rel > 0x7fffffffLL || rel < -0x80000000LL) { fprintf(out, "ERR далеко\n"); fclose(out); return 0; }
        unsigned char nb[5]; nb[0] = 0xE9; *(int32_t *)(nb + 1) = (int32_t)rel;
        if (!patch5(f, nb)) { fprintf(out, "ERR защита памяти\n"); fclose(out); return 0; }
        g_hooked = 1;
        fprintf(out, "OK hook ключ %016llX\n", (unsigned long long)g_keyname);
        unsigned char *f2 = g_base + RVA_SNK;
        if (!memcmp(f2, PRO2, 6)) {
            snk_cont = (uint64_t)(f2 + 6);
            unsigned char *t2 = g_tramp + 16;
            t2[0] = 0xFF; t2[1] = 0x25; *(int32_t *)(t2 + 2) = 0; *(void **)(t2 + 6) = (void *)snk_stub;
            FlushInstructionCache(GetCurrentProcess(), t2, 16);
            unsigned char nb2[5]; nb2[0] = 0xE9; *(int32_t *)(nb2 + 1) = (int32_t)(t2 - (f2 + 5));
            if (patch5(f2, nb2)) { g_hooked2 = 1; fprintf(out, "OK hook2\n"); }
        } else fprintf(out, "ERR hook2 пролог\n");
    } else if (!strcmp(cmd, "clear")) { g_na = 0; g_n = 0; g_ns = 0; fprintf(out, "OK clear\n"); }
    else if (!strcmp(cmd, "unhook")) {
        if (g_hooked) patch5(f, PRO);
        if (g_hooked2) patch5(g_base + RVA_SNK, PRO2);
        g_hooked2 = 0;
        g_hooked = 0;
        fprintf(out, "OK unhook\n");
    } else {
        long n = g_n;
        fprintf(out, "OK всего записей float %lld, отобрано %ld, сейчас %llu\n", g_all, n, (unsigned long long)GetTickCount64());
        for (int k = 0; k < g_ns; k++) fprintf(out, "ПРИСЕД-КОМПОНЕНТ %llX узнал о CrouchAmountInput %lld раз, последний в %llu\n", (unsigned long long)g_s[k].comp, g_s[k].n, (unsigned long long)g_s[k].t);
        for (int k = 0; k < g_na; k++) fprintf(out, "СВОД вызов %llX доска %llX ключ %llX раз %lld ненулевых %lld последнее %.2f в %llu\n",
            (unsigned long long)g_a[k].caller, (unsigned long long)g_a[k].board, (unsigned long long)g_a[k].key, g_a[k].n, g_a[k].nz, g_a[k].last, (unsigned long long)g_a[k].t);
        long from = n > NR ? n - NR : 0;
        for (long i = from; i < n; i++) {
            Rec *r = &g_r[i % NR];
            fprintf(out, "%llu %llX %llX %.2f\n", (unsigned long long)r->t, (unsigned long long)r->caller, (unsigned long long)r->board, r->v);
        }
    }
    fclose(out);
    return 0;
}
