# LN2Couch pad_reader: читает все XInput-геймпады (слоты 0..3) напрямую
# и раз в ~15 мс пишет их состояние в pads.txt рядом с этим файлом.
# Нужен потому, что Little Nightmares II принимает ввод только с одного
# геймпада, а второй до движка не доходит.
# Запускается модом автоматически и сам закрывается, когда закрыта игра.

$ErrorActionPreference = 'SilentlyContinue'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $dir 'pads.txt'
$tmp = Join-Path $dir 'pads.tmp'
$vibf = Join-Path $dir 'vib.txt'
# v4.77: вибрация по просьбе мода (vib.txt: «слот образец»)
$vq = New-Object System.Collections.ArrayList   # (время мс, слот, сила)

# один экземпляр
$created = $false
$mutex = New-Object System.Threading.Mutex($true, 'Global\LN2Couch_pad_reader', [ref]$created)
if (-not $created) { exit }

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class LN2XInput {
    [StructLayout(LayoutKind.Sequential)]
    public struct GAMEPAD { public ushort wButtons; public byte bLeftTrigger; public byte bRightTrigger;
        public short sThumbLX; public short sThumbLY; public short sThumbRX; public short sThumbRY; }
    [StructLayout(LayoutKind.Sequential)]
    public struct STATE { public uint dwPacketNumber; public GAMEPAD Gamepad; }
    [DllImport("xinput1_4.dll", EntryPoint="XInputGetState")] static extern uint Get14(uint i, out STATE s);
    [DllImport("xinput9_1_0.dll", EntryPoint="XInputGetState")] static extern uint Get910(uint i, out STATE s);
    [StructLayout(LayoutKind.Sequential)]
    public struct VIBRATION { public ushort wLeftMotorSpeed; public ushort wRightMotorSpeed; }
    [DllImport("xinput1_4.dll", EntryPoint="XInputSetState")] static extern uint Set14(uint i, ref VIBRATION v);
    [DllImport("xinput9_1_0.dll", EntryPoint="XInputSetState")] static extern uint Set910(uint i, ref VIBRATION v);
    public static void Vib(uint i, ushort l, ushort r) {
        VIBRATION v = new VIBRATION(); v.wLeftMotorSpeed = l; v.wRightMotorSpeed = r;
        try { Set14(i, ref v); } catch { try { Set910(i, ref v); } catch {} }
    }
    static int which = 0;
    public static uint Get(uint i, out STATE s) {
        if (which == 0) { try { uint r = Get14(i, out s); return r; } catch { which = 1; } }
        return Get910(i, out s);
    }
}
"@

$game = 'Little_Nightmares_II_Enhanced-Win64-Shipping'
$seq = 0
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$lastCheck = 0
$mva = $null; $ver = 0
try { $mmf = [System.IO.MemoryMappedFiles.MemoryMappedFile]::CreateOrOpen('Local\LN2Couch_pads', 1024); $mva = $mmf.CreateViewAccessor() } catch { $mva = $null }
while ($true) {
    $seq++
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append("seq=$seq")
    for ($i = 0; $i -lt 4; $i++) {
        $s = New-Object LN2XInput+STATE
        $r = [LN2XInput]::Get([uint32]$i, [ref]$s)
        if ($r -eq 0) {
            $g = $s.Gamepad
            [void]$sb.Append(";$i," + $g.sThumbLX + "," + $g.sThumbLY + "," + $g.sThumbRX + "," + $g.sThumbRY + "," + $g.wButtons + "," + $g.bLeftTrigger + "," + $g.bRightTrigger)
        }
    }
    # вибрация: новые просьбы мода
    if ([System.IO.File]::Exists($vibf)) {
        $lines = @()
        try { $lines = [System.IO.File]::ReadAllLines($vibf); [System.IO.File]::Delete($vibf) } catch {}
        $now = $sw.ElapsedMilliseconds
        foreach ($l in $lines) {
            if ($l -match '^(\d+) (\w+)$') {
                $sl = [int]$matches[1]; $pt = $matches[2]
                if ($pt -eq 'on') { [void]$vq.Add(@($now, $sl, 45000)); [void]$vq.Add(@(($now + 600), $sl, 0)) }
                elseif ($pt -eq 'wait') { [void]$vq.Add(@($now, $sl, 35000)); [void]$vq.Add(@(($now + 150), $sl, 0)); [void]$vq.Add(@(($now + 350), $sl, 35000)); [void]$vq.Add(@(($now + 500), $sl, 0)) }
                else { [void]$vq.Add(@($now, $sl, 30000)); [void]$vq.Add(@(($now + 150), $sl, 0)) }
            }
        }
    }
    if ($vq.Count -gt 0) {
        $now = $sw.ElapsedMilliseconds
        $keep = New-Object System.Collections.ArrayList
        foreach ($e in $vq) { if ($e[0] -le $now) { [LN2XInput]::Vib([uint32]$e[1], [uint16]$e[2], [uint16]$e[2]) } else { [void]$keep.Add($e) } }
        $vq = $keep
    }
    # v0.9.350: через общую память — мод читает без диска. Файл остаётся запасным путём
    if ($mva) {
        try {
            $by = [System.Text.Encoding]::ASCII.GetBytes($sb.ToString())
            $ver += 2
            $mva.Write(0, [int]($ver - 1)); [System.Threading.Thread]::MemoryBarrier()
            $mva.WriteArray(8, $by, 0, $by.Length); $mva.Write(4, [int]$by.Length)
            [System.Threading.Thread]::MemoryBarrier(); $mva.Write(0, [int]$ver)
        } catch {}
    }
    if (-not $mva -or $mva.ReadInt32(1020) -ne 1 -or $seq % 20 -eq 1) { try {
        [System.IO.File]::WriteAllText($tmp, $sb.ToString())
        [System.IO.File]::Copy($tmp, $out, $true)
    } catch {} }
    # раз в 3 с: если игры нет — выходим
    if ($sw.ElapsedMilliseconds - $lastCheck -gt 3000) {
        $lastCheck = $sw.ElapsedMilliseconds
        if (-not (Get-Process -Name $game -ErrorAction SilentlyContinue)) { break }
    }
    Start-Sleep -Milliseconds 15
}
Remove-Item $out, $tmp -ErrorAction SilentlyContinue
