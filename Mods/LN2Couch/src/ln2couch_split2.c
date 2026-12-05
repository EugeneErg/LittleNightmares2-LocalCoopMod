/*
 * ln2couch_split2.dll — LN2Couch: swap the halves of the split screen (left/right and, since v2, top/bottom)
 * (restored from the binary, matches ln2couch_split.dll by behaviour).
 *
 * Swaps the halves in the engine's screen layout table itself
 * (GameViewportClient::SplitscreenInfo), not by reordering players:
 * player 1 stays first for the game.
 *
 * Called from Lua: package.loadlib(SPLIT_DLL, "ln2_split")() — no Lua API is used.
 *   request  ue4ss/Mods/LN2Couch/native/split_req.txt : "<GameViewportClient address hex> <p2Left 0|1>"
 *   response ue4ss/Mods/LN2Couch/native/split_out.txt : "OK ..." or "ERR ..."
 *
 * Build:
 *   x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_split.dll ln2couch_split.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#include <math.h>

#define OUT_PATH "ue4ss/Mods/LN2Couch/native/split_out.txt"
#define REQ_PATH "ue4ss/Mods/LN2Couch/native/split_req.txt"

/* memory is committed, without PAGE_NOACCESS / PAGE_GUARD, and [p, p+n) lies inside the region */
static int rvOK(const void *p, size_t n, int needWrite)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p) return 0;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    if (needWrite && !(mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE))) return 0;
    return (const char *)mi.BaseAddress + mi.RegionSize >= (const char *)p + n;
}

static int eq(float a, float b) { return fabsf(a - b) < 0.001f; }

/* FPerPlayerSplitscreenData: SizeX, SizeY, OriginX, OriginY */
typedef struct { float sx, sy, ox, oy; } Half;
/* TArray<FPerPlayerSplitscreenData> */
typedef struct { Half *data; int num, max; } HalfArr;

__declspec(dllexport) int ln2_split(void *L)
{
    (void)L;
    FILE *out = fopen(OUT_PATH, "w");
    if (!out) return 0;

    FILE *rq = fopen(REQ_PATH, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }
    unsigned long long vpAddr = 0; int p2Left = 0;
    if (fscanf(rq, "%llx %d", &vpAddr, &p2Left) != 2) {
        fclose(rq); fprintf(out, "ERR запрос не прочитан\n"); fclose(out); return 0;
    }
    fclose(rq);

    char *vp = (char *)(uintptr_t)vpAddr;
    if (!vp || !rvOK(vp, 0x800, 0)) { fprintf(out, "ERR экран не читается\n"); fclose(out); return 0; }

    /* Look for TArray<TArray<FPerPlayerSplitscreenData>> SplitscreenInfo in the object:
       element 1 (TwoPlayer_Horizontal) and element 2 (TwoPlayer_Vertical) each have 2 halves */
    for (int off = 0x28; off != 0x7f0; off += 8) {
        HalfArr *outer = (HalfArr *)(vp + off);
        int n = outer->num;
        if (n < 5 || n > 16 || n > outer->max) continue;
        if (!outer->data || !rvOK(outer->data, (size_t)n * 16, 0)) continue;
        HalfArr *types = (HalfArr *)outer->data;
        if (types[1].num != 2 || types[2].num != 2) continue;
        Half *h = types[1].data;
        if (!h || !rvOK(h, 0x20, 0)) continue;
        Half *v = types[2].data;
        if (!v || !rvOK(v, 0x20, 1)) continue;

        /* horizontal (top/bottom): {1, .5, 0, oy0} {1, .5, 0, oy1}; standard oy0=0, oy1=.5 (v2: may be swapped) */
        if (!(eq(h[0].sx, 1) && eq(h[0].sy, .5f) && eq(h[0].ox, 0) &&
              eq(h[1].sx, 1) && eq(h[1].sy, .5f) && eq(h[1].ox, 0) &&
              ((eq(h[0].oy, 0) && eq(h[1].oy, .5f)) || (eq(h[0].oy, .5f) && eq(h[1].oy, 0)))))
            continue;
        if (!rvOK(h, 0x20, 1)) continue;

        /* vertical (left/right): {.5, 1, ox0, 0} {.5, 1, ox1, 0} */
        const char *was = NULL;
        if (eq(v[0].sx, .5f) && eq(v[0].sy, 1) && eq(v[0].oy, 0) &&
            eq(v[1].sx, .5f) && eq(v[1].sy, 1) && eq(v[1].oy, 0)) {
            if (eq(v[0].ox, 0) && eq(v[1].ox, .5f)) was = "обычно";
            else if (eq(v[0].ox, .5f) && eq(v[1].ox, 0)) was = "переставлено";
        }
        if (!was) {
            fprintf(out, "ERR таблица найдена (+0x%x), но половины необычные: %.2f/%.2f\n",
                    off, (double)v[0].ox, (double)v[1].ox);
            fclose(out);
            return 0;
        }
        const char *now;
        /* v2: p2Left = «игрок 2 первым»: слева при делении слева/справа И сверху при делении сверху/снизу */
        if (p2Left) { v[0].ox = .5f; v[1].ox = 0;   h[0].oy = .5f; h[1].oy = 0;   now = "справа/снизу"; }
        else        { v[0].ox = 0;   v[1].ox = .5f; h[0].oy = 0;   h[1].oy = .5f; now = "слева/сверху"; }
        fprintf(out, "OK таблица +0x%x, было %s, теперь игрок 1 %s\n", off, was, now);
        fclose(out);
        return 1;
    }
    fprintf(out, "ERR таблица половин экрана не найдена\n");
    fclose(out);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) { (void)h; (void)r; (void)p; return TRUE; }
