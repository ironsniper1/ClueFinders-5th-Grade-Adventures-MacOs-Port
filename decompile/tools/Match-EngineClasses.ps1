# Maps the game's classes (notes\classes\classes.tsv, one per vtable) to the engine DLLs' classes by their
# virtual-function tables: a DLL exports each table as ??_7Class@@6B@, and slot i of the game's table and of
# the DLL's table hold the same function when tools\Match-EngineNames.ps1 matched them.
# Also counts the direct method matches inside each game class namespace.
# A game class gets a DLL name when the vtable evidence is >= 2 agreeing slots, at least 2/3 of the
# slots that both tables have matched, and no other game class has stronger evidence for that DLL class.
# Output: notes\engine_match\classes.tsv
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$dir = Join-Path $Root 'notes\engine_match'
function Open-Pe($path) {
  $b = [IO.File]::ReadAllBytes($path)
  $pe = [BitConverter]::ToUInt32($b, 0x3c); $opt = $pe + 24; $nsec = [BitConverter]::ToUInt16($b, $pe + 6); $osz = [BitConverter]::ToUInt16($b, $pe + 20)
  $secs = for ($i = 0; $i -lt $nsec; $i++) { $s = $opt + $osz + 40 * $i; [pscustomobject]@{ name = [Text.Encoding]::ASCII.GetString($b, $s, 8).TrimEnd([char]0); va = [BitConverter]::ToUInt32($b, $s + 12); size = [Math]::Max([BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 16)); raw = [BitConverter]::ToUInt32($b, $s + 20) } }
  [pscustomobject]@{ b = $b; base = [BitConverter]::ToUInt32($b, $opt + 28); secs = $secs; opt = $opt }
}
function Off($p, [uint32]$va) { $rva = $va - $p.base; foreach ($s in $p.secs) { if ($rva -ge $s.va -and $rva -lt $s.va + $s.size) { return [int]($rva - $s.va + $s.raw) } }; -1 }
function InText($p, [uint32]$va) { $rva = $va - $p.base; foreach ($s in $p.secs) { if ($s.name -eq '.text' -and $rva -ge $s.va -and $rva -lt $s.va + $s.size) { return $true } }; $false }
function Follow($p, [uint32]$va) {   # through incremental-link thunks (E9 rel32)
  for ($k = 0; $k -lt 4; $k++) { $o = Off $p $va; if ($o -lt 0 -or $p.b[$o] -ne 0xE9) { break }; $va = [uint32](($va + 5 + [BitConverter]::ToInt32($p.b, $o + 1)) -band 0xffffffff) }
  $va
}
function Slots($p, [uint32]$va, [int]$max) {
  $list = @(); $o = Off $p $va
  for ($i = 0; $i -lt $max; $i++) { $v = [BitConverter]::ToUInt32($p.b, $o + 4 * $i); if (-not (InText $p $v)) { break }; $list += '{0:x8}' -f (Follow $p $v) }
  $list
}
$m = Import-Csv (Join-Path $dir 'matches.tsv') -Delimiter "`t"
$g2r = @{}; foreach ($x in $m) { $g2r[$x.game] = "$($x.dll)|$($x.dllAddr)" }
# DLL vtables from the export table
$dllV = @()
foreach ($bin in 'TLCLLTrinketcore.dll', 'TLCLLShelldll.dll', 'ompp32x.tlc') {
  $p = Open-Pe (Join-Path $Root "bin\$bin"); $dd = $p.opt + 96
  $eo = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $dd))
  $nn = [BitConverter]::ToUInt32($p.b, $eo + 24); $names = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 32))
  $ords = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 36)); $funcs = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 28))
  for ($i = 0; $i -lt $nn; $i++) {
    $no = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $names + 4 * $i)); $e = $no; while ($p.b[$e] -ne 0) { $e++ }
    $sym = [Text.Encoding]::ASCII.GetString($p.b, $no, $e - $no)
    if ($sym -notmatch '^\?\?_7(\w+)@@6B(.*)@$') { continue }
    $cls = $Matches[1]; $part = $Matches[2]   # 6B@ = the main table; 6B<base>@ = a secondary one
    $ord = [BitConverter]::ToUInt16($p.b, $ords + 2 * $i)
    $va = [uint32]($p.base + [BitConverter]::ToUInt32($p.b, $funcs + 4 * $ord))
    $dllV += [pscustomobject]@{ bin = $bin; cls = $cls; secondary = [bool]$part; va = '{0:x8}' -f $va; slots = @(Slots $p $va 400) }
  }
}
$game = Open-Pe (Join-Path $Root 'bin\5THAD32.EXE')
$classes = Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t"
$fnNs = @{}   # direct method matches per game namespace
foreach ($x in $m) { if ($x.dllReal -ne 'True') { continue }; $gc = if ($x.gameName -match '^(.+)::[^:]+$') { $Matches[1] } else { '' }; $dc = if ($x.dllName -match '^(.+)::[^:]+$') { $Matches[1] } else { '' }; if ($gc -and $dc) { if (-not $fnNs[$gc]) { $fnNs[$gc] = @{} }; $fnNs[$gc][$dc] = 1 + [int]$fnNs[$gc][$dc] } }
$cand = foreach ($c in $classes) {
  $gs = @(Slots $game ([Convert]::ToUInt32($c.vtable, 16)) ([Math]::Max(1, [int]$c.slots)))
  $best = $null
  foreach ($v in $dllV | Where-Object { -not $_.secondary }) {
    $agree = 0; $both = 0
    for ($i = 0; $i -lt [Math]::Min($gs.Count, $v.slots.Count); $i++) {
      $k = $g2r[$gs[$i]]; if (-not $k) { continue }
      $both++; if ($k -eq "$($v.bin)|$($v.slots[$i])") { $agree++ }
    }
    if ($agree -and (-not $best -or $agree -gt $best.agree -or ($agree -eq $best.agree -and [Math]::Abs($v.slots.Count - $gs.Count) -lt [Math]::Abs($best.v.slots.Count - $gs.Count)))) { $best = [pscustomobject]@{ v = $v; agree = $agree; both = $both } }
  }
  $fm = $fnNs[$c.name]
  $fmText = if ($fm) { ($fm.GetEnumerator() | Sort-Object Value -Descending | ForEach-Object { "$($_.Key)×$($_.Value)" }) -join ', ' } else { '' }
  [pscustomobject]@{ vtable = $c.vtable; gameName = $c.name; slots = $gs.Count; dllClass = $(if ($best) { $best.v.cls } else { '' }); dll = $(if ($best) { $best.v.bin } else { '' })
    dllSlots = $(if ($best) { $best.v.slots.Count } else { 0 }); agree = $(if ($best) { $best.agree } else { 0 }); matchedSlots = $(if ($best) { $best.both } else { 0 }); methodMatches = $fmText; accept = $false; reason = '' }
}
# A derived class that overrides nothing has the same slots as its base, so several game classes agree
# with one DLL table. The DLL class goes to the base-most of them (the one most of the others derive
# from, by the game's own base chain in classes.tsv), then to the one with most agreeing slots.
$byName = @{}; foreach ($c in $classes) { $byName[$c.name] = $c }
function Ancestors($n) { $a = @(); $x = $byName[$n]; $k = 0; while ($x -and $x.base -and $k -lt 20) { $a += $x.base; $x = $byName[$x.base]; $k++ }; $a }
foreach ($x in $cand) {
  if (-not $x.dllClass) { $x.reason = 'no vtable slot matched'; continue }
  if ($x.agree -lt 2) { $x.reason = 'only 1 agreeing slot'; continue }
  if ($x.agree * 3 -lt $x.matchedSlots * 2) { $x.reason = "only $($x.agree) of $($x.matchedSlots) matched slots agree"; continue }
  $x.accept = $true; $x.reason = 'vtable'
}
foreach ($grp in $cand | Where-Object accept | Group-Object dllClass) {
  if ($grp.Count -eq 1) { continue }
  $names = @($grp.Group | ForEach-Object gameName)
  $keep = $grp.Group | Sort-Object { - @($names | Where-Object { (Ancestors $_) -contains $x.gameName }).Count } | Select-Object -First 1
  $score = @{}; foreach ($x in $grp.Group) { $n = $x.gameName; $score[$n] = @($names | Where-Object { (Ancestors $_) -contains $n }).Count }
  $keep = $grp.Group | Sort-Object { - $score[$_.gameName] }, { - $_.agree } | Select-Object -First 1
  foreach ($x in $grp.Group) { if ($x -ne $keep) { $x.accept = $false; $x.reason = "derives from or shares slots with $($keep.gameName), which is $($x.dllClass)" } }
  # siblings that tie (none is the base of the others): no way to tell which one is the DLL class
  if ($score[$keep.gameName] -eq 0 -and @($grp.Group | Where-Object { $_ -ne $keep -and $_.agree -eq $keep.agree }).Count) { $keep.accept = $false; $keep.reason = "ties with sibling classes for $($keep.dllClass)" }
}
# constructor/destructor evidence for classes the vtables left open
$taken = @{}; foreach ($x in $cand | Where-Object accept) { $taken[$x.dllClass] = 1 }
# a class renamed by an earlier run has its functions under the new name
$prev = @{}; $pp = Join-Path $dir 'classes.plan.tsv'; if (Test-Path $pp) { foreach ($r in Import-Csv $pp -Delimiter "`t") { $prev[$r.old] = $r.new } }
foreach ($x in $cand | Where-Object { -not $_.accept }) {
  $ct = @($m | Where-Object { $_.dllReal -eq 'True' -and ($_.gameName -like "$($x.gameName)::*" -or ($prev[$x.gameName] -and $_.gameName -like "$($prev[$x.gameName])::*")) -and $_.dllName -match '^(\w+)::~?(\w+)$' -and $Matches[1] -eq $Matches[2] } | ForEach-Object { ($_.dllName -split '::')[0] } | Select-Object -Unique)
  if ($ct.Count -eq 1 -and -not $taken.ContainsKey($ct[0]) -and (-not $x.dllClass -or $x.dllClass -eq $ct[0])) {
    $x.accept = $true; $x.reason = "constructor/destructor matches $($ct[0])"; $x.dllClass = $ct[0]; $taken[$ct[0]] = 1
  }
}
# a game class that already has a script name keeps it (RSmackerMovie is the launcher's RBinkMovie)
foreach ($x in $cand | Where-Object accept) { if ($x.gameName -notmatch '^Class_' -and $x.gameName -ne $x.dllClass) { $x.reason += "; keeps its game name ($($x.gameName))" } }$cand | Export-Csv (Join-Path $dir 'classes.tsv') -Delimiter "`t" -NoTypeInformation
"DLL vtables: $($dllV.Count) ($(@($dllV | Where-Object { -not $_.secondary }).Count) main); game classes: $($cand.Count); mapped: $(@($cand | Where-Object accept).Count) (renamed from Class_: $(@($cand | Where-Object { $_.accept -and $_.gameName -like 'Class_*' }).Count))"
