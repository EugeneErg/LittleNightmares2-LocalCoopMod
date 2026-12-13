# v0.9.210: какие части пазла проверяют, КТО их держит (PuzzlePieceActor.IsThisPieceBeingUsedBy, exe 0x12B8CC0).
# Аргумент (байт после вызова): 0 никто, 1 ?, 2 игрок, 3 напарник, 4 оба (состояние piece+0x4FD; пишет StartAction
# exe 0x12C0980: роль решается в миг хвата по признакам героя). Класс с проверкой 2/3/4 — «вещь на двоих»: Шестой
# игрока 2 у неё нужен признак «напарник», иначе с признаками 3 она одна засчитывается за «обоих» (люк PP_PullOpenVentCo-op).
# Вход: папка с распакованными .uasset/.uexp (мост: выборка из Helios-WindowsNoEditor.pak). Нужен /tmp/kflow3.py.
import os, re, subprocess, sys
d = sys.argv[1]; os.chdir(d)
for f in sorted(os.listdir('.')):
    if not f.endswith('.uasset') or b'IsThisPieceBeingUsedBy' not in open(f, 'rb').read(): continue
    out = subprocess.run(['timeout', '120', 'python3', '/tmp/kflow3.py', f[:-7]], capture_output=True, text=True).stdout.split('\n')
    args = []
    for i, l in enumerate(out):
        if "'call', 'IsThisPieceBeingUsedBy'" in l:
            m = next((re.search(r"'byte', (\d+)", x) for x in out[i + 1:i + 4] if "'byte'" in x), None)
            args.append(int(m.group(1)) if m else '?')
    print(f[:-7], args)
