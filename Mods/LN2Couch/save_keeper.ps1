# LN2Couch: хранитель контрольных точек (v2) — каждую новую точку кладёт в архив (LN2Saves\cp\<hash>),
# просит мод сделать миниатюру и держит индекс для меню загрузки игры (cp_index.txt)
$ErrorActionPreference = 'SilentlyContinue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'saves_common.ps1')
$mtx = New-Object Threading.Mutex($false, 'Local\LN2SaveKeeper')
if (-not $mtx.WaitOne(0)) { exit }
New-Item -ItemType Directory -Force -Path $LNCp | Out-Null
$log = Join-Path $LNArch '_keeper_log.txt'
function L($s) { Add-Content -LiteralPath $log -Value ((Get-Date -Format 'yyyy-MM-dd HH:mm:ss ') + $s) -Encoding UTF8 }
L 'хранитель запущен (v3)'
$mig = LN-Migrate; if ($mig) { L "перенёс в новое хранилище: $mig" }
$shotReq = Join-Path $LNMod 'shot_req.txt'
Remove-Item -LiteralPath $shotReq -Force
Remove-Item -LiteralPath (Join-Path $LNMod 'thumb_slot.txt') -Force
Remove-Item -LiteralPath (Join-Path $LNMod 'thumb_hash.txt') -Force
Remove-Item -LiteralPath (Join-Path $LNMod 'newgame_slot.txt') -Force
Remove-Item -LiteralPath (Join-Path $LNMod 'pos_req.txt') -Force
LN-WriteIndex
$seen = @{}
$pending = $null     # @{ hash; t }
$newGame = $null     # @{ slot; t }
$sawGame = $false; $noGame = 0
while ($true) {
  $dirty = $false
  $g = Get-Process | Where-Object { $_.Path -like '*Helios*Win64*' } | Select-Object -First 1
  foreach ($f in @(Get-ChildItem -LiteralPath $LNSave -Filter 'Data_*_*.sav')) {
    $k = $f.Name; $t = $f.LastWriteTimeUtc.Ticks
    if ($seen[$k] -ne $t) {
      Start-Sleep -Milliseconds 1500
      $f.Refresh(); if ($f.LastWriteTimeUtc.Ticks -ne $t) { continue }   # ещё пишется
      $first = -not $seen.ContainsKey($k)
      $r = LN-Snapshot $f.FullName 'игра сохранила точку'
      if ($r -and $r.new) {
        L ('новая точка: ' + $r.dir)
        # новая игра в этот слот — старые точки слота убираем (в _удалённые)
        $ms = [regex]::Match($f.Name, '^Data_(\d+)_'); $fs = if ($ms.Success) { [int]$ms.Groups[1].Value } else { -1 }
        if ($newGame -and $newGame.slot -eq $fs -and ((Get-Date) - $newGame.t).TotalSeconds -lt 300) {
          $trash = Join-Path $LNArch ('_удалённые\' + (Get-Date -Format 'yyyy-MM-dd HH.mm.ss') + ' слот ' + ($fs + 1))
          $moved = 0
          foreach ($d in @(Get-ChildItem -LiteralPath $LNCp -Directory)) {
            if ($d.Name -eq $r.hash) { continue }
            $o = LN-ReadInfo $d.FullName
            if ($o -and [int]$o.slot -eq $fs) {
              New-Item -ItemType Directory -Force -Path $trash | Out-Null
              Move-Item -LiteralPath $d.FullName -Destination $trash -Force; $moved++
            }
          }
          L ("новая игра в слоте {0}: старые точки убраны ({1}) в {2}" -f ($fs + 1), $moved, $trash)
          $newGame = $null
        }
        # свежая точка самой игры (не при запуске хранителя) — просим мод снять миниатюру
        if ($g -and -not $first -and ((Get-Date).ToUniversalTime().Ticks - $t) -lt [TimeSpan]::FromSeconds(20).Ticks) {
          # v3: мод запишет, где в этот миг стояли герои (только в кооперативе) — время записи файла, мс
          $ms = ([DateTimeOffset]$f.LastWriteTimeUtc).ToUnixTimeMilliseconds()
          Add-Content -LiteralPath (Join-Path $LNMod 'pos_req.txt') -Value ("{0}`t{1}`t{2}" -f $r.hash, $ms, $r.dir) -Encoding ASCII
          $pending = @{ hash = $r.hash; t = Get-Date }
          Set-Content -LiteralPath $shotReq -Value $r.hash -Encoding ASCII
        }
      }
      $seen[$k] = $t; $dirty = $true
    }
  }
  # мод: в меню «Новая игра» выбран слот — ждём первую точку новой игры
  $ng = Join-Path $LNMod 'newgame_slot.txt'
  if (Test-Path -LiteralPath $ng) {
    $sl = (Get-Content -LiteralPath $ng -Raw).Trim(); Remove-Item -LiteralPath $ng -Force
    if ($sl -match '^\d$') { $newGame = @{ slot = [int]$sl; t = Get-Date }; L ("новая игра: выбран слот {0}" -f ([int]$sl + 1)) }
  }
  if ($newGame -and ((Get-Date) - $newGame.t).TotalSeconds -ge 300) { L 'новая игра: точки так и не было — старые не трогаю'; $newGame = $null }
  # мод: на загруженной точке герой уже стоит — у точки нет миниатюры, снимаем сейчас (хеш точки от мода)
  $th = Join-Path $LNMod 'thumb_hash.txt'
  if (Test-Path -LiteralPath $th) {
    $h = (Get-Content -LiteralPath $th -Raw).Trim(); Remove-Item -LiteralPath $th -Force
    $cd = Join-Path $LNCp $h
    if ($h -and -not $pending -and (Test-Path -LiteralPath $cd) -and -not (Test-Path -LiteralPath (Join-Path $cd 'thumb.png'))) {
      $pending = @{ hash = $h; t = Get-Date }
      Set-Content -LiteralPath $shotReq -Value $h -Encoding ASCII
      L ("миниатюра для загруженной точки: {0}" -f $h)
    }
  }
  if ($pending) {
    $shot = Get-ChildItem -LiteralPath $LNShots -Filter 'HighresScreenshot*.png' | Where-Object { $_.LastWriteTime -gt $pending.t } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($shot) {
      Start-Sleep -Milliseconds 700
      $dst = Join-Path (Join-Path $LNCp $pending.hash) 'thumb.png'
      Move-Item -LiteralPath $shot.FullName -Destination $dst -Force
      if (Test-Path -LiteralPath $dst) { L ('миниатюра: ' + $dst) } else { L ('миниатюра не перенесена: ' + $shot.FullName) }
      $pending = $null; $dirty = $true
    } elseif (((Get-Date) - $pending.t).TotalSeconds -gt 60) {
      L ('миниатюры не дождался: ' + $pending.hash); Remove-Item -LiteralPath $shotReq -Force; $pending = $null
    }
  }
  if ($dirty) { LN-WriteIndex }
  if ($g) { $sawGame = $true; $noGame = 0 } else { $noGame++ }
  if ($sawGame -and $noGame -ge 15) { L 'игра закрыта — хранитель выходит'; break }
  if (-not $sawGame -and $noGame -ge 300) { break }
  Start-Sleep -Seconds 1
}
