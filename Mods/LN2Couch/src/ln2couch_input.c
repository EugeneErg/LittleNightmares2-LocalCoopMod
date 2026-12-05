/*
 * ln2couch_input4.dll — LN2Couch: input for the second controller + reading the input lock
 * (restored from the binary, matches ln2couch_input4.dll by behaviour).
 *
 * The game is built for a single player: only controller 1's input component gets bindings
 * (controller 1 has 11 axes and 37 actions, the second has 0). ln2_bind calls the same game
 * function that enables a pair's bindings — for the second controller's pair, without
 * touching the first.
 * ln2_lock reads the "InputLockedCounter" value on a pawn's chalkboard with the same game call
 * the controller makes.
 *
 * Called from Lua: package.loadlib(IN_DLL, "ln2_bind" | "ln2_lock")() — no Lua API is used.
 *   ln2_bind: native/in_req.txt   "<PlayerController address hex>"     -> native/in_out.txt
 *   ln2_lock: native/lock_req.txt  lines "<name> <pawn address hex>"   -> native/lock_out.txt
 *
 * Game function addresses are offsets from the start of the exe (Little Nightmares II
 * Enhanced, the current Steam build); before each call the first bytes are checked
 * (SIG_*), and on another game version the library does nothing and writes "ERR версия игры другая".
 *
 * Build:
 *   x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch_input4.dll ln2couch_input.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define IN_OUT   "ue4ss/Mods/LN2Couch/native/in_out.txt"
#define IN_REQ   "ue4ss/Mods/LN2Couch/native/in_req.txt"
#define LOCK_OUT "ue4ss/Mods/LN2Couch/native/lock_out.txt"
#define LOCK_REQ "ue4ss/Mods/LN2Couch/native/lock_req.txt"

/* ---- game function offsets in the exe ---- */
#define OFF_GETMODULE  0x12577b0   /* returns the object holding the game's input stack (+0x38)          */
#define OFF_ACTIVATE   0x1252940   /* (stack, index): enable the bindings of a stack pair                */
#define OFF_WEAKSET    0x1697520   /* FWeakObjectPtr::operator=(UObject*)                                */
#define OFF_SETUPIC    0x1225e20   /* APlayerController::SetupInputComponent (vtable slot +0x340)        */
#define OFF_CBGETINT   0x10e30f0   /* read an int chalkboard value: (board, &result, &key)               */
#define OFF_KEY_LOCKED 0x515cdc0   /* the global key "/Controller/InputLockedCounter"                    */

/* first bytes of the functions — the version check (as in the original binary) */
static const unsigned char SIG_ACTIVATE[16]  = {0x4c,0x8b,0xdc,0x56,0x48,0x81,0xec,0x90, 0x00,0x00,0x00,0x4c,0x63,0xc2,0x48,0x8b};
static const unsigned char SIG_CBGETINT[16]  = {0x48,0x8b,0xc4,0x48,0x89,0x58,0x08,0x48, 0x89,0x68,0x18,0x48,0x89,0x70,0x20,0x57};
static const unsigned char SIG_SETUPIC[13]   = {0x40,0x55,0x57,0x48,0x8b,0xec,0x48,0x83, 0xec,0x58,0x48,0x8b,0xf9};
static const unsigned char SIG_WEAKSET[16]   = {0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b, 0xd9,0x48,0x85,0xd2,0x74,0x1a,0x8b,0x52};
static const unsigned char SIG_GETMODULE[15] = {0x40,0x53,0x48,0x83,0xec,0x20,0x41,0xb8, 0x01,0x00,0x00,0x00,0x48,0x8d,0x15};

typedef void *(*GetModuleFn)(void);
typedef void  (*ActivateFn)(void *stack, int index);
typedef void  (*WeakSetFn)(void *weak, void *obj);
typedef void  (*SetupICFn)(void *pc);
typedef void  (*CbGetIntFn)(void *board, void *result, void *key);

/* FWeakObjectPtr */
typedef struct { int index, serial; } Weak;
/* stack pair: bindings (TArray pointer) + whose (weak pointer to the controller) */
typedef struct { void *binds; Weak owner; } Pair;
/* TArray<Pair> */
typedef struct { void *data; int num, max; } Arr;

static int readable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!p) return 0;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return (const char *)mi.BaseAddress + mi.RegionSize >= (const char *)p + n;
}

static void rd32(const void *p, int *v) { if (readable(p, 4)) *v = *(const int *)p; }
static void *rdptr(const void *p) { return readable(p, 8) ? *(void *const *)p : NULL; }

/* input component of the controller (AActor::InputComponent, +0x100): number of axis and action bindings */
static void icCounts(char *pc, int *axis, int *actions)
{
    *axis = -1; *actions = -1;
    char *ic = (char *)rdptr(pc + 0x100);
    if (ic) { rd32(ic + 0xd8, axis); rd32(ic + 0x118, actions); }
}

__declspec(dllexport) int ln2_bind(void *L)
{
    (void)L;
    FILE *out = fopen(IN_OUT, "w");
    if (!out) return 0;

    char *base = (char *)GetModuleHandleW(NULL);
    if (memcmp(base + OFF_GETMODULE, SIG_GETMODULE, sizeof SIG_GETMODULE) ||
        memcmp(base + OFF_ACTIVATE,  SIG_ACTIVATE,  sizeof SIG_ACTIVATE)  ||
        memcmp(base + OFF_WEAKSET,   SIG_WEAKSET,   sizeof SIG_WEAKSET)   ||
        memcmp(base + OFF_SETUPIC,   SIG_SETUPIC,   sizeof SIG_SETUPIC)) {
        fprintf(out, "ERR версия игры другая — функции на месте не найдены\n");
        fclose(out); return 0;
    }
    GetModuleFn getModule = (GetModuleFn)(base + OFF_GETMODULE);
    ActivateFn  activate  = (ActivateFn)(base + OFF_ACTIVATE);
    WeakSetFn   weakSet   = (WeakSetFn)(base + OFF_WEAKSET);
    SetupICFn   setupIC   = (SetupICFn)(base + OFF_SETUPIC);

    /* second controller address */
    unsigned long long a = 0;
    FILE *rq = fopen(IN_REQ, "r");
    if (rq) { if (fscanf(rq, "%llx", &a) != 1) a = 0; fclose(rq); }
    char *pc = (char *)(uintptr_t)a;
    if (!pc || !readable(pc + 0xc, 4)) {
        fprintf(out, "ERR нет адреса второго контроллера\n"); fclose(out); return 0;
    }
    int pcIndex = *(int *)(pc + 0xc);              /* UObject::InternalIndex */

    /* the game's input stack */
    char *mod = (char *)getModule();
    Arr *stack = mod ? (Arr *)rdptr(mod + 0x38) : NULL;
    if (!stack || !readable(stack, 0xc) || (unsigned)stack->num > 0x40) {
        fprintf(out, "ERR стек ввода игры не найден\n"); fclose(out); return 0;
    }
    int count = stack->num;
    fprintf(out, "STACK %d\n", count);

    /* pairs in the stack; look for the second controller's one */
    int found = -1;
    Pair *e = (Pair *)stack->data;
    for (int i = 0; i < count; i++, e++) {
        int idx = -1, binds = -1;
        if (e && readable(e, 8)) {
            void *b = e->binds;
            rd32(&e->owner.index, &idx);
            if (b) rd32((char *)b + 8, &binds);
        } else {
            rd32(&e->owner.index, &idx);
        }
        if (idx == pcIndex) {
            fprintf(out, "ENTRY %d idx=%d binds=%d%s\n", i, pcIndex, binds, " PC2");
            found = i;
        } else {
            fprintf(out, "ENTRY %d idx=%d binds=%d%s\n", i, idx, binds, "");
        }
    }

    int axis, actions, own = -1;
    icCounts(pc, &axis, &actions);
    rd32(pc + 0x580, &own);                        /* the controller's own bindings (TArray at +0x578) */
    fprintf(out, "PC2 IC axis=%d actions=%d, своих привязок %d\n", axis, actions, own);
    if (axis > 0) { fprintf(out, "OK уже включено\n"); fclose(out); return 0; }

    if (found >= 0) {
        /* the pair is in the stack — enable it */
        activate(stack, found);
        fprintf(out, "сделано: включил пару %d из стека\n", found);
    } else if (own > 0) {
        /* no pair in the stack — build one from its own bindings and enable it via a one-element temporary array */
        Pair p; p.binds = pc + 0x578; p.owner.index = -1; p.owner.serial = 0;
        weakSet(&p.owner, pc);
        Arr tmp; tmp.data = &p; tmp.num = 1; tmp.max = 1;
        activate(&tmp, 0);
        fprintf(out, "сделано: включил свои привязки второго (пара вне стека, idx=%d)\n", p.owner.index);
    } else {
        /* no bindings at all — set up the second's input again (virtual SetupInputComponent) */
        void **vt = (void **)rdptr(pc);
        if (!vt || !readable(vt + 0x340 / 8, 8) || vt[0x340 / 8] != (void *)setupIC) {
            fprintf(out, "ERR у второго контроллера другая функция настройки ввода\n");
            fclose(out); return 0;
        }
        int last = count - 1;
        setupIC(pc);
        int now = 0;
        rd32(&stack->num, &now);
        fprintf(out, "сделано: настройка ввода второго заново, в стеке теперь %d\n", now);
        /* the setup pushed a new pair on top — give the top back to controller 1's pair */
        if (now > count && last != -1) {
            activate(stack, last);
            fprintf(out, "сделано: вернул привязки паре %d (контроллер 1)\n", last);
        }
    }

    icCounts(pc, &axis, &actions);
    fprintf(out, "OK у второго теперь axis=%d actions=%d\n", axis, actions);
    fclose(out);
    return 0;
}

__declspec(dllexport) int ln2_lock(void *L)
{
    (void)L;
    FILE *out = fopen(LOCK_OUT, "w");
    if (!out) return 0;

    char *base = (char *)GetModuleHandleW(NULL);
    if (memcmp(base + OFF_CBGETINT, SIG_CBGETINT, sizeof SIG_CBGETINT)) {
        fprintf(out, "ERR версия игры другая\n"); fclose(out); return 0;
    }
    CbGetIntFn cbGetInt = (CbGetIntFn)(base + OFF_CBGETINT);

    FILE *rq = fopen(LOCK_REQ, "r");
    if (!rq) { fprintf(out, "ERR нет запроса\n"); fclose(out); return 0; }

    char name[32]; unsigned long long a;
    while (fscanf(rq, "%31s %llx", name, &a) == 2) {
        char *pawn = (char *)(uintptr_t)a;
        char *comp = pawn ? (char *)rdptr(pawn + 0x500) : NULL;   /* chalkboard component */
        void *board = comp ? rdptr(comp + 0x28) : NULL;            /* the chalkboard itself */
        if (!board) { fprintf(out, "%s доски нет\n", name); continue; }
        struct { int value; unsigned char has; char pad[11]; } res;
        memset(&res, 0, sizeof res);
        cbGetInt(board, &res, base + OFF_KEY_LOCKED);
        fprintf(out, "%s блокировка=%d есть=%d\n", name, res.value, (int)res.has);
    }
    fclose(rq);
    fclose(out);
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) { (void)h; (void)r; (void)p; return TRUE; }
