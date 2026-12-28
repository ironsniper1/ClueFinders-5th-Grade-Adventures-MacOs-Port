# Names the entries of the game's <Class>_vtbl structures after the engine's virtual methods.
# The DLLs export their vtables (??_7Class@@6B@) and the functions in them (?method@Class@@...), so slot k
# of DLL class C is method M when the function there is exported as M of C, or of a class whose own exported
# table has that same function at slot k (an inherited slot). Several names at one address (a shared empty
# function) are told apart that way; a slot whose names still disagree is left alone.
# A game class takes slot names from the nearest class in its own base chain (notes\classes\classes.tsv,
# names translated by notes\engine_match\classes.plan.tsv) that was matched to a DLL class; slots past the
# end of that DLL table are new virtuals of the game and keep their names.
# Output: notes\engine_match\vslots.plan.tsv  (vtbl, slot, name, evidence)  for scripts\ApplyVtableSlotNames.java
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Dump)   # -Dump "bin|Class" prints that DLL table with its export names
$ErrorActionPreference = 'Stop'
function Open-Pe($path) {
  $b = [IO.File]::ReadAllBytes($path)
  $pe = [BitConverter]::ToUInt32($b, 0x3c); $opt = $pe + 24; $nsec = [BitConverter]::ToUInt16($b, $pe + 6); $osz = [BitConverter]::ToUInt16($b, $pe + 20)
  $secs = for ($i = 0; $i -lt $nsec; $i++) { $s = $opt + $osz + 40 * $i; [pscustomobject]@{ name = [Text.Encoding]::ASCII.GetString($b, $s, 8).TrimEnd([char]0); va = [BitConverter]::ToUInt32($b, $s + 12); size = [Math]::Max([BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 16)); raw = [BitConverter]::ToUInt32($b, $s + 20) } }
  [pscustomobject]@{ b = $b; base = [BitConverter]::ToUInt32($b, $opt + 28); secs = $secs; opt = $opt }
}
function Off($p, [uint32]$va) { $rva = $va - $p.base; foreach ($s in $p.secs) { if ($rva -ge $s.va -and $rva -lt $s.va + $s.size) { return [int]($rva - $s.va + $s.raw) } }; -1 }
function InText($p, [uint32]$va) { $rva = $va - $p.base; foreach ($s in $p.secs) { if ($s.name -eq '.text' -and $rva -ge $s.va -and $rva -lt $s.va + $s.size) { return $true } }; $false }
function Follow($p, [uint32]$va) { for ($k = 0; $k -lt 4; $k++) { $o = Off $p $va; if ($o -lt 0 -or $p.b[$o] -ne 0xE9) { break }; $va = [uint32](($va + 5 + [BitConverter]::ToInt32($p.b, $o + 1)) -band 0xffffffff) }; $va }

# ---- DLL side
$dll = @{}        # "bin|Class" -> list of slot addresses
$names = @{}      # "bin|addr" -> list of @{ m; c }
foreach ($bin in 'TLCLLTrinketcore.dll', 'TLCLLShelldll.dll', 'ompp32x.tlc') {
  $p = Open-Pe (Join-Path $Root "bin\$bin"); $dd = $p.opt + 96
  $eo = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $dd))
  $nn = [BitConverter]::ToUInt32($p.b, $eo + 24); $nt = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 32))
  $ords = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 36)); $funcs = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $eo + 28))
  $tables = @()
  for ($i = 0; $i -lt $nn; $i++) {
    $no = Off $p ($p.base + [BitConverter]::ToUInt32($p.b, $nt + 4 * $i)); $e = $no; while ($p.b[$e] -ne 0) { $e++ }
    $sym = [Text.Encoding]::ASCII.GetString($p.b, $no, $e - $no)
    $ord = [BitConverter]::ToUInt16($p.b, $ords + 2 * $i)
    $va = [uint32]($p.base + [BitConverter]::ToUInt32($p.b, $funcs + 4 * $ord))
    if ($sym -match '^\?\?_7(\w+)@@6B@$') { $tables += [pscustomobject]@{ cls = $Matches[1]; va = $va }; continue }
    $m = $null; $c = $null
    if ($sym -match '^\?\?_[GE](\w+)@@') { $m = 'dtor'; $c = $Matches[1] }
    elseif ($sym -match '^\?\?1(\w+)@@') { $m = 'dtor'; $c = $Matches[1] }
    elseif ($sym -match '^\?([A-Za-z_]\w*)@(\w+)@@') { $m = $Matches[1]; $c = $Matches[2] }
    if (-not $m) { continue }
    $k = "$bin|{0:x8}" -f (Follow $p $va)
    if (-not $names[$k]) { $names[$k] = @() }
    $names[$k] += [pscustomobject]@{ m = $m; c = $c }
  }
  $starts = @($tables | ForEach-Object { $_.va } | Sort-Object)
  foreach ($t in $tables) {
    $next = $starts | Where-Object { $_ -gt $t.va } | Select-Object -First 1
    $o = Off $p $t.va; $list = @()
    for ($i = 0; $i -lt 400; $i++) {
      if ($next -and $t.va + 4 * $i -ge $next) { break }
      $v = [BitConverter]::ToUInt32($p.b, $o + 4 * $i); if (-not (InText $p $v)) { break }
      $list += '{0:x8}' -f (Follow $p $v)
    }
    $dll["$bin|$($t.cls)"] = $list
  }
}
function Slot-Name($bin, $cls, [int]$k) {
  $tab = $dll["$bin|$cls"]; if (-not $tab -or $k -ge $tab.Count) { return $null }
  $a = $tab[$k]; $cand = @($names["$bin|$a"])
  if (-not $cand.Count) { return $null }
  # the class itself, else any class whose own table has this function at slot k
  $own = @($cand | Where-Object c -eq $cls | ForEach-Object m | Select-Object -Unique)
  if ($own.Count -eq 1) { return [pscustomobject]@{ name = $own[0]; from = "$cls"; addr = $a } }
  $inh = @($cand | Where-Object { $t = $dll["$bin|$($_.c)"]; $t -and $k -lt $t.Count -and $t[$k] -eq $a } | ForEach-Object m | Select-Object -Unique)
  if ($inh.Count -eq 1) { $c = ($cand | Where-Object m -eq $inh[0] | Select-Object -First 1).c; return [pscustomobject]@{ name = $inh[0]; from = $c; addr = $a } }
  $null
}

if ($Dump) { $t = $dll[$Dump]; for ($k = 0; $k -lt $t.Count; $k++) { $bin = ($Dump -split '\|')[0]; '{0,3} {1} {2}' -f $k, $t[$k], ((@($names["$bin|$($t[$k])"]) | ForEach-Object { "$($_.c)::$($_.m)" }) -join ', ') }; return }
# ---- game side
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
function Tr($n) { if ($n -and $ren.ContainsKey($n)) { $ren[$n] } else { $n } }
$map = @{}; foreach ($x in Import-Csv (Join-Path $Root 'notes\engine_match\classes.tsv') -Delimiter "`t") { if ($x.accept -eq 'True' -and $x.dll) { $map[(Tr $x.gameName)] = @{ bin = $x.dll; cls = $x.dllClass } } }
$base = @{}; $slots = @{}; $gvt = @{}
foreach ($c in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $n = Tr $c.name; $base[$n] = Tr $c.base; $slots[$n] = [int]$c.slots; $gvt[$n] = $c.vtable }
# known function pairs: game address -> "bin|dll address"
$g2r = @{}; foreach ($x in Import-Csv (Join-Path $Root 'notes\engine_match\matches.tsv') -Delimiter "`t") { $g2r[$x.game] = "$($x.dll)|$($x.dllAddr)" }
$game = Open-Pe (Join-Path $Root 'bin\5THAD32.EXE')
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("vtbl`tslot`tname`tevidence")
$named = 0; $classesUsed = 0; $shifted = 0; $skippedGap = 0
foreach ($g in $base.Keys | Sort-Object) {
  # nearest mapped class in the chain
  $x = $g; $guard = 0; while ($x -and -not $map.ContainsKey($x) -and $guard++ -lt 30) { $x = $base[$x] }
  if (-not $x -or -not $map.ContainsKey($x)) { continue }
  $d = $map[$x]; $tab = $dll["$($d.bin)|$($d.cls)"]; if (-not $tab) { continue }
  # the game's table, and the pins: slot k holds a function matched to the DLL function at DLL slot j
  $o = Off $game ([Convert]::ToUInt32($gvt[$g], 16)); $gs = @()
  for ($k = 0; $k -lt $slots[$g]; $k++) { $v = [BitConverter]::ToUInt32($game.b, $o + 4 * $k); if (-not (InText $game $v)) { break }; $gs += '{0:x8}' -f (Follow $game $v) }
  $pins = @(); $lastJ = -1; $lastD = 0
  for ($k = 0; $k -lt $gs.Count; $k++) {
    $r = $g2r[$gs[$k]]; if (-not $r) { continue }
    $rb, $ra = $r -split '\|'; if ($rb -ne $d.bin) { continue }
    $js = @(for ($j = 0; $j -lt $tab.Count; $j++) { if ($tab[$j] -eq $ra -and $j -gt $lastJ) { $j } })
    if (-not $js.Count) { continue }
    $j = $js | Sort-Object { [Math]::Abs(($_ - $k) - $lastD) } | Select-Object -First 1   # a shared function sits in several slots
    $pins += [pscustomobject]@{ k = $k; j = $j }; $lastJ = $j; $lastD = $j - $k
  }
  if (-not $pins.Count) { continue }
  # offset for slot k: its own pin, or the pins on both sides when they agree; before the first pin only
  # when that pin has offset 0 (the tables start together)
  $off = @{}
  foreach ($p in $pins) { $off[$p.k] = $p.j - $p.k }
  for ($i = 0; $i -lt $pins.Count; $i++) {
    $a = $pins[$i]; $da = $a.j - $a.k
    if ($i -eq 0 -and $da -eq 0) { for ($k = 0; $k -lt $a.k; $k++) { $off[$k] = 0 } }
    if ($i + 1 -lt $pins.Count) {
      $b = $pins[$i + 1]
      if ($b.j - $b.k -eq $da) { for ($k = $a.k + 1; $k -lt $b.k; $k++) { $off[$k] = $da } } else { $skippedGap += $b.k - $a.k - 1 }
    }
  }
  $any = $false
  foreach ($k in $off.Keys | Sort-Object) {
    $s = Slot-Name $d.bin $d.cls ($k + $off[$k]); if (-not $s) { continue }
    $via = if ($x -ne $g) { " (via base $x)" } else { '' }
    $sh = if ($off[$k]) { $shifted++; " (game slot $k = DLL slot $($k + $off[$k]))" } else { '' }
    $out.Add("$g`_vtbl`t$k`t$($s.name)`t$($s.from)::$($s.name) in slot $($k + $off[$k]) of $($d.bin) ??_7$($d.cls)@@6B@ @ $($s.addr)$via$sh")
    $named++; $any = $true
  }
  if ($any) { $classesUsed++ }
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\engine_match\vslots.plan.tsv'), $out)
"DLL tables: $($dll.Count); game vtables with DLL slot names: $classesUsed; slots planned: $named ($shifted at a shifted position); slots between disagreeing pins left: $skippedGap"