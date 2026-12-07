# Little Nightmares II Enhanced — local co-op mod (LN2Couch)

UE4SS Lua mod + native helper DLL. Player 2 controls Six on a second gamepad. Work in progress (alpha).

## Где что лежит / Layout

```
Mods/LN2Couch/                  ← эту папку целиком копировать в игру
├─ Scripts/main.lua             сам мод (Lua, UE4SS)
├─ native/ln2couch41.dll        родная библиотека (собрана из src/ln2couch.c)
├─ sp_categories.txt            таблица точек появления Шестой (данные)
├─ sp_overrides.txt             ручные исключения к ней
├─ enabled.txt                  метка UE4SS «мод включён»
├─ save_keeper.ps1, saves_common.ps1   резервные копии сохранений
├─ ENGINE_NOTES.md              заметки по движку (не нужны в игре)
└─ src/                         исходники DLL (не нужны в игре)
   ├─ ln2couch.c                ЕДИНСТВЕННЫЙ актуальный исходник DLL
   ├─ BUILD.txt                 что внутри и как собрать
   └─ ln2couch_*.c              старые отдельные модули, только для истории
docs/                           справочник (KNOWLEDGE.md), баги (BUGS.md), разборы уровней
tools/                          скрипты анализа exe и паков
```

## Установка / Install

1. Установить [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) в `…\Little Nightmares II Enhanced\Helios\Binaries\Win64\`.
2. Скопировать `Mods/LN2Couch` в `…\Helios\Binaries\Win64\ue4ss\Mods\LN2Couch\`
   (итог: `…\ue4ss\Mods\LN2Couch\Scripts\main.lua` и `…\ue4ss\Mods\LN2Couch\native\ln2couch41.dll`).
3. Подключить два геймпада, запустить игру.

## Сборка DLL / Build

```
x86_64-w64-mingw32-gcc -O2 -shared -static-libgcc -o ln2couch41.dll ln2couch.c -Wl,--kill-at
```
Готовая DLL уже лежит в `Mods/LN2Couch/native/`.

## Знания об игре
Сводный справочник: [docs/KNOWLEDGE.md](docs/KNOWLEDGE.md); подробности по версиям — Mods/LN2Couch/ENGINE_NOTES.md.
