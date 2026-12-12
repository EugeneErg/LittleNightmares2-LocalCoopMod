/*
 * ln2abi.dll — снять переопределение умений героя ровно так, как это делает сама игра.
 * Игра (exe 0x118CB10, Apply) хранит в записи списка FlowControl (+0x3F0 / куча +0x630, число +0x638, запись 0x90)
 * по +0x88 АДРЕС исходных данных (переменную сценария, переданную по ссылке). Remove (exe 0x11A7090(flow, данные, источник))
 * ищет запись по этому адресу. Из Lua UFunction получает копию — адрес не совпадает, запрет не снимается.
 * Здесь: Remove вызывается с тем самым адресом из записи. Запрос: native/abi_req.txt «flow ключ источник» (hex),
 * ответ native/abi_out.txt «OK было N стало M» | ERR …
 * Сборка: x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2abi.dll ln2abi.c -Wl,--kill-at
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define REQF "ue4ss/Mods/LN2Couch/native/abi_req.txt"
#define OUTF "ue4ss/Mods/LN2Couch/native/abi_out.txt"
#define RVA_REMOVE 0x11A7090
static const unsigned char REMOVE_HEAD[4] = {0x48, 0x89, 0x5C, 0x24};   /* mov [rsp+..], rbx — проверка сборки */

typedef char (__fastcall *RemoveFn)(void *flow, void *data, void *caller);

static int readable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(p, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return (const char *)p + n <= (const char *)mi.BaseAddress + mi.RegionSize;
}

__declspec(dllexport) int ln2_abi(void *L)
{
    (void)L;
    FILE *out = fopen(OUTF, "w");
    if (!out) return 0;
    unsigned long long flow = 0, key = 0, caller = 0;
    FILE *rq = fopen(REQF, "r");
    if (!rq || fscanf(rq, "%llx %llx %llx", &flow, &key, &caller) != 3) { if (rq) fclose(rq); fprintf(out, "ERR запрос\n"); fclose(out); return 0; }
    fclose(rq);
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    unsigned char *f = base + RVA_REMOVE;
    if (!readable(f, 8)) { fprintf(out, "ERR нет функции\n"); fclose(out); return 0; }
    if (!readable((void *)flow, 0x640) || !readable((void *)caller, 0x20)) { fprintf(out, "ERR адреса\n"); fclose(out); return 0; }
    int before = *(int *)(flow + 0x638);
    /* ключ обязан быть в списке — иначе ничего не зовём */
    unsigned long long heap = *(unsigned long long *)(flow + 0x630);
    unsigned long long arr = heap ? heap : flow + 0x3F0;
    int found = -1;
    for (int i = 0; i < before && i < 64; i++) {
        if (!readable((void *)(arr + i * 0x90ULL), 0x90)) break;
        if (*(unsigned long long *)(arr + i * 0x90ULL + 0x88) == key) { found = i; break; }
    }
    if (found < 0) { fprintf(out, "ERR ключа нет в списке (записей %d)\n", before); fclose(out); return 0; }
    (void)REMOVE_HEAD;
    char r = ((RemoveFn)f)((void *)flow, (void *)key, (void *)caller);
    int after = *(int *)(flow + 0x638);
    fprintf(out, "OK было %d стало %d ответ %d запись %d\n", before, after, (int)r, found);
    fclose(out);
    return 0;
}
