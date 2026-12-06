# Общие функции архива контрольных точек LN2Couch (v2: плоское хранилище cp\<hash>, индекс для меню игры, миниатюры)
$Global:LNMod   = $PSScriptRoot
$Global:LNSave  = Join-Path $env:LOCALAPPDATA 'Helios\Saved\SaveGames'
$Global:LNShots = Join-Path $env:LOCALAPPDATA 'Helios\Saved\Screenshots\WindowsNoEditor'
$Global:LNArch  = Join-Path ((Resolve-Path (Join-Path $PSScriptRoot '..\..\..\..\..\..')).Path) 'LN2Saves'
$Global:LNCp    = Join-Path $Global:LNArch 'cp'
# главы: ключ прогресса -> номер и название (как в меню игры)
$Global:LNChapters = [ordered]@{
  'Wilderness' = @(1, 'Пустошь'); 'School' = @(2, 'Школа'); 'Hospital' = @(3, 'Больница');
  'PaleCity' = @(4, 'Бледный город'); 'City' = @(4, 'Бледный город'); 'SignalTower' = @(5, 'Сигнальная башня'); 'Tower' = @(5, 'Сигнальная башня')
}
function LN-Latin1([string]$p) { [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($p)) }
function LN-Hash([string]$p) { (Get-FileHash -Algorithm MD5 -LiteralPath $p).Hash }
function LN-Chapter([string]$key) {
  foreach ($k in $Global:LNChapters.Keys) { if ($key -match $k) { return $Global:LNChapters[$k] } }
  return @(9, $key)
}
function LN-Info([string]$data, [string]$prog) {
  $r = [ordered]@{ chapterKey = '?'; chapterIdx = 9; chapter = '?'; area = '?'; areaNum = 9999; areaName = '?'; start = '?'; startName = '?'; path = '' }
  try {
    $s = LN-Latin1 $data
    $k = $s.IndexOf('/Spawning Systems/Persistent/Current Player Start')
    if ($k -ge 0) {
      $m = [regex]::Match($s.Substring($k, [Math]::Min(3000, $s.Length - $k)), '/Game/Levels/[A-Za-z0-9_/\.:]+')
      if ($m.Success) {
        $r.path = $m.Value
        $lvl = ($m.Value -split '/')[-1]
        $area = ($lvl -split '\.')[0]
        $ps = ''
        $i = $m.Value.IndexOf('PersistentLevel.'); if ($i -ge 0) { $ps = $m.Value.Substring($i + 16) }
        $r.area = $area
        $n = [regex]::Match($area, '_(\d{2,4})_'); if ($n.Success) { $r.areaNum = [int]$n.Groups[1].Value }
        $an = $area -replace '^LVL_', '' -replace '^GC_', '' -replace '^(\d+_)+', ''
        $r.areaName = ($an -replace '_', ' ').Trim()
        $sn = $ps -replace '^BP_HeliosPlayerStart_?', '' -replace '^HeliosPlayerStart_?', '' -replace '_', ' '
        if (-not $sn.Trim()) { $sn = '' }
        $r.start = $ps; $r.startName = $sn.Trim()
      }
    }
  } catch {}
  try {
    if ($prog -and (Test-Path -LiteralPath $prog)) {
      $p = LN-Latin1 $prog
      $m2 = [regex]::Match($p, 'PLVL_[A-Za-z0-9_]+')
      if ($m2.Success) { $r.chapterKey = $m2.Value }
    }
  } catch {}
  $key = $r.chapterKey; if ($key -eq '?') { $key = $r.path }
  $c = LN-Chapter $key
  $r.chapterIdx = $c[0]; $r.chapter = $c[1]
  return $r
}
function LN-ReadInfo([string]$dir) {
  try { return (Get-Content -LiteralPath (Join-Path $dir 'info.json') -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { return $null }
}
function LN-WriteInfo([string]$dir, $o) { ($o | ConvertTo-Json) | Set-Content -LiteralPath (Join-Path $dir 'info.json') -Encoding UTF8 }
# снимок слота в архив: вернёт @{ hash; dir; new }
function LN-Snapshot([string]$data, [string]$why) {
  $fn = [IO.Path]::GetFileName($data)
  $m = [regex]::Match($fn, '^Data_(\d+)_(.+)\.sav$'); if (-not $m.Success) { return $null }
  $slot = $m.Groups[1].Value; $id = $m.Groups[2].Value
  $prog = Join-Path $Global:LNSave ("ProgressionMetaData_{0}_{1}.sav" -f $slot, $id)
  $h = LN-Hash $data
  $dir = Join-Path $Global:LNCp $h
  if (Test-Path -LiteralPath (Join-Path $dir 'info.json')) { return @{ hash = $h; dir = $dir; new = $false } }
  New-Item -ItemType Directory -Force -Path $dir | Out-Null
  Copy-Item -LiteralPath $data -Destination $dir -Force
  if (Test-Path -LiteralPath $prog) { Copy-Item -LiteralPath $prog -Destination $dir -Force }
  $inf = LN-Info (Join-Path $dir $fn) (Join-Path $dir ([IO.Path]::GetFileName($prog)))
  $t = (Get-Item -LiteralPath $data).LastWriteTime
  $o = [ordered]@{ chapter = $inf.chapter; chapterIdx = $inf.chapterIdx; chapterKey = $inf.chapterKey; area = $inf.areaName; areaNum = $inf.areaNum; start = $inf.startName; startPath = $inf.path;
    slot = [int]$slot; id = $id; time = $t.ToString('yyyy-MM-dd HH:mm:ss'); hash = $h; why = $why }
  LN-WriteInfo $dir $o
  return @{ hash = $h; dir = $dir; new = $true }
}
# старое дерево (Глава\Место\Точка\время) -> cp\<hash>
function LN-Migrate {
  New-Item -ItemType Directory -Force -Path $Global:LNCp | Out-Null
  $n = 0
  foreach ($j in @(Get-ChildItem -LiteralPath $Global:LNArch -Recurse -Filter 'info.json' -ErrorAction SilentlyContinue)) {
    $d = $j.DirectoryName
    if ($d.StartsWith($Global:LNCp, 'OrdinalIgnoreCase') -or $d -like '*\_перед загрузкой*' -or $d -like '*\_удалённые*') { continue }
    $data = Get-ChildItem -LiteralPath $d -Filter 'Data_*.sav' | Select-Object -First 1
    if (-not $data) { continue }
    $old = LN-ReadInfo $d
    $h = LN-Hash $data.FullName
    $dst = Join-Path $Global:LNCp $h
    if (-not (Test-Path -LiteralPath $dst)) {
      New-Item -ItemType Directory -Force -Path $dst | Out-Null
      Get-ChildItem -LiteralPath $d -File | Where-Object { $_.Name -like 'Data_*' -or $_.Name -like 'ProgressionMetaData_*' -or $_.Name -eq 'thumb.png' } | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $dst -Force }
      $prog = Get-ChildItem -LiteralPath $dst -Filter 'ProgressionMetaData_*.sav' | Select-Object -First 1
      $inf = LN-Info (Join-Path $dst $data.Name) ($(if ($prog) { $prog.FullName } else { '' }))
      $o = [ordered]@{ chapter = $inf.chapter; chapterIdx = $inf.chapterIdx; chapterKey = $inf.chapterKey; area = $inf.areaName; areaNum = $inf.areaNum; start = $inf.startName; startPath = $inf.path;
        slot = [int]$old.slot; id = $old.id; time = $old.time; hash = $h; why = $old.why }
      LN-WriteInfo $dst $o
      $n++
    }
    Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue
  }
  # пустые папки старого дерева
  Get-ChildItem -LiteralPath $Global:LNArch -Directory | Where-Object { $_.FullName -ne $Global:LNCp -and $_.Name -ne '_перед загрузкой' -and $_.Name -ne '_удалённые' } | ForEach-Object {
    if (-not (Get-ChildItem -LiteralPath $_.FullName -Recurse -File)) { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
  }
  Remove-Item -LiteralPath (Join-Path $Global:LNArch '_hashes.txt') -Force -ErrorAction SilentlyContinue
  return $n
}
# индекс для меню игры (мод читает ue4ss\Mods\LN2Couch\cp_index.txt)
# P<tab>папка сохранений | S<tab>слот<tab>id<tab>хеш текущего | C<tab>слот<tab>порядок<tab>хеш<tab>глава<tab>место<tab>время<tab>папка<tab>миниатюра<tab>Data<tab>Progression
function LN-WriteIndex {
  $lines = New-Object Collections.Generic.List[string]
  $lines.Add("P`t" + $Global:LNSave)
  $lines.Add("A`t" + $Global:LNCp)   # v3: архив точек (мод читает pos.txt точки)
  $cur = @{}
  foreach ($f in @(Get-ChildItem -LiteralPath $Global:LNSave -Filter 'Data_*_*.sav' -ErrorAction SilentlyContinue)) {
    $m = [regex]::Match($f.Name, '^Data_(\d+)_(.+)\.sav$'); if (-not $m.Success) { continue }
    $s = [int]$m.Groups[1].Value
    $h = ''; try { $h = LN-Hash $f.FullName } catch {}
    $cur[$s] = $h
    $lines.Add("S`t$s`t$($m.Groups[2].Value)`t$h`t" + ([DateTimeOffset]$f.LastWriteTimeUtc).ToUnixTimeMilliseconds())
  }
  $all = @()
  foreach ($d in @(Get-ChildItem -LiteralPath $Global:LNCp -Directory -ErrorAction SilentlyContinue)) {
    $o = LN-ReadInfo $d.FullName; if (-not $o) { continue }
    $data = Get-ChildItem -LiteralPath $d.FullName -Filter 'Data_*.sav' | Select-Object -First 1; if (-not $data) { continue }
    $prog = Get-ChildItem -LiteralPath $d.FullName -Filter 'ProgressionMetaData_*.sav' | Select-Object -First 1
    $th = Join-Path $d.FullName 'thumb.png'
    $all += [pscustomobject]@{ o = $o; dir = $d.FullName; data = $data.Name; prog = $(if ($prog) { $prog.Name } else { '-' }); thumb = $(if (Test-Path -LiteralPath $th) { $th } else { '' });
      place = ('{0}|{1}|{2}' -f $o.chapterIdx, $o.area, $o.start); slot = [int]$o.slot; time = [string]$o.time }
  }
  foreach ($sg in ($all | Group-Object slot)) {
    $s = [int]$sg.Name
    $places = @($sg.Group | Group-Object place)
    # порядок мест внутри одного уровня — по тому, когда место впервые встретилось
    $first = @{}; foreach ($p in $places) { $first[$p.Name] = ($p.Group | Sort-Object time | Select-Object -First 1).time }
    $rank = @{}
    foreach ($ag in ($places | Group-Object { $_.Group[0].o.chapterIdx.ToString() + '|' + $_.Group[0].o.areaNum })) {
      $i = 0; foreach ($p in ($ag.Group | Sort-Object { $first[$_.Name] })) { $rank[$p.Name] = $i; $i++ }
    }
    foreach ($p in $places) {
      $g = @($p.Group | Sort-Object time -Descending)
      $e = $g | Where-Object { $cur.ContainsKey($s) -and $_.o.hash -eq $cur[$s] } | Select-Object -First 1
      if (-not $e) { $e = $g[0] }
      $th = $e.thumb; if (-not $th) { $x = $g | Where-Object { $_.thumb } | Select-Object -First 1; if ($x) { $th = $x.thumb } }
      if (-not $th) { $th = '-' }
      $o = $e.o
      # v3: порядок — по главе, внутри главы — когда место впервые встретилось в этом слоте
      # (номера уровней игры с порядком прохождения не совпадают)
      $fs = 0; try { $fs = [int64](([datetime]::ParseExact($first[$p.Name], 'yyyy-MM-dd HH:mm:ss', $null)).ToString('yyyyMMddHHmmss')) } catch {}
      $order = [int64]$o.chapterIdx * 100000000000000 + $fs
      $place = [string]$o.area; if ($o.start -and $o.start -ne $o.area) { $place = $place + ' · ' + $o.start }
      $tm = $e.time; try { $tm = ([datetime]::ParseExact($e.time, 'yyyy-MM-dd HH:mm:ss', $null)).ToString('dd.MM.yyyy HH:mm') } catch {}
      $lines.Add(("C`t{0}`t{1}`t{2}`t{3}`t{4}`t{5}`t{6}`t{7}`t{8}`t{9}" -f $s, $order, $o.hash, $o.chapter, $place, $tm, $e.dir, $th, $e.data, $e.prog))
    }
  }
  $tmp = Join-Path $Global:LNMod 'cp_index.tmp'
  [IO.File]::WriteAllText($tmp, ($lines -join "`n") + "`n", (New-Object Text.UTF8Encoding($false)))
  Move-Item -LiteralPath $tmp -Destination (Join-Path $Global:LNMod 'cp_index.txt') -Force
}
