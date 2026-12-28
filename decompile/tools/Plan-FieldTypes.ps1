# Types struct fields and globals that hold object pointers, from the casts the decompiler already prints.
# Evidence: a field or global passed as `this` to a method of class X, which shows as
#   X::method((X *)this->field_0xN, ...)      in a method of class S (this is S *)
#   X::method((X *)DAT_00xxxxxx, ...)  /  X::method((X *)g_name, ...)
# Each such call is one vote for "holds an X". A field gets a type when every vote is a class on one line of
# the class hierarchy; the most derived one wins (a base-class method is called on a derived object with a
# cast to the base). Votes that disagree leave the field alone.
# A field is declared by the most basic class in S's chain whose struct still covers the offset, so the type
# goes there (ApplyFieldTypes.java copies it to every flattened subclass).
# Output: notes\classes\field_types.plan.tsv (kind struct|global, owner, offset|address, type, votes, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
# class hierarchy and struct sizes
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
function Tr($n) { if ($n -and $ren.ContainsKey($n)) { $ren[$n] } else { $n } }
$base = @{}; $size = @{}
foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $n = Tr $x.name; $base[$n] = Tr $x.base; $size[$n] = [int]$x.size }
function Chain($n) { $l = @(); $g = 0; while ($n -and $g++ -lt 30) { $l += $n; $n = $base[$n] }; $l }   # self first
function Related($a, $b) { (Chain $a) -contains $b -or (Chain $b) -contains $a }
$known = @{}; foreach ($k in $base.Keys) { $known[$k] = 1 }

$votes = @{}   # key -> list of @{ cls; where }
$heads = [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $c.Length }
  $body = $c.Substring($h.Index, $end - $h.Index)
  $self = [regex]::Match($body, '__thiscall\s+\w+::\S+\s*\(\s*(\w+) \*this\b')
  $S = if ($self.Success) { $self.Groups[1].Value } else { $null }
  foreach ($m in [regex]::Matches($body, '\b(\w+)::~?\w+\s*\(\s*\((\w+) \*\)(this->field_0x([0-9a-f]+)|(DAT_[0-9a-f]{8}|g_\w+))\s*[,)]')) {
    $X = $m.Groups[2].Value
    if ($m.Groups[1].Value -ne $X -or -not $known[$X]) { continue }   # the cast must be to the method's own class
    if ($m.Groups[4].Success -and $m.Groups[4].Value) {
      if (-not $S -or -not $known[$S]) { continue }
      $off = [Convert]::ToInt32($m.Groups[4].Value, 16)
      # declaring class: the most basic class in S's chain whose struct covers the offset
      $owner = $S; foreach ($b in (Chain $S)) { if ($size[$b] -gt $off + 3) { $owner = $b } }
      $k = "struct|$owner|0x$($m.Groups[4].Value)"
    } else { $k = "global||$($m.Groups[5].Value)" }
    if (-not $votes[$k]) { $votes[$k] = [System.Collections.Generic.List[object]]::new() }
    $votes[$k].Add(@{ cls = $X; how = 'cast'; where = "$($h.Groups[1].Value) @ $($h.Groups[2].Value)" })
  }
  # stores: this->field_0xN = (int)p / DAT_x = p, where p is declared X * in this function
  $decl = @{}; foreach ($d in [regex]::Matches($body, '(?m)^\s+(\w+) \*(\w+);')) { if ($known[$d.Groups[1].Value]) { $decl[$d.Groups[2].Value] = $d.Groups[1].Value } }
  if ($decl.Count) {
    foreach ($m in [regex]::Matches($body, '(?m)^\s*(this->field_0x([0-9a-f]+)|(DAT_[0-9a-f]{8}|g_\w+)) = (?:\((?:int|uint|undefined4|void \*|int \*|undefined4 \*)\))?(\w+);')) {
      $X = $decl[$m.Groups[4].Value]; if (-not $X) { continue }
      if ($m.Groups[2].Success -and $m.Groups[2].Value) {
        if (-not $S -or -not $known[$S]) { continue }
        $off = [Convert]::ToInt32($m.Groups[2].Value, 16)
        $owner = $S; foreach ($b in (Chain $S)) { if ($size[$b] -gt $off + 3) { $owner = $b } }
        $k = "struct|$owner|0x$($m.Groups[2].Value)"
      } else { $k = "global||$($m.Groups[3].Value)" }
      if (-not $votes[$k]) { $votes[$k] = [System.Collections.Generic.List[object]]::new() }
      $votes[$k].Add(@{ cls = $X; how = 'store'; where = "$($h.Groups[1].Value) @ $($h.Groups[2].Value)" })
    }
  }
}
function Lca($list) { $first = Chain $list[0]; foreach ($c0 in $first) { $all = $true; foreach ($x in $list) { if ((Chain $x) -notcontains $c0) { $all = $false } }; if ($all) { return $c0 } }; $null }
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("kind`towner`tat`ttype`tvotes`tevidence")
$typed = 0; $conflict = 0; $confl = @()
foreach ($k in $votes.Keys | Sort-Object) {
  $v = $votes[$k]
  $stores = @($v | Where-Object { $_.how -eq 'store' } | ForEach-Object { $_.cls } | Select-Object -Unique)
  $casts = @($v | Where-Object { $_.how -eq 'cast' } | ForEach-Object { $_.cls } | Select-Object -Unique)
  $pick = $null
  if ($stores.Count) {
    # a field typed as a base holds any subclass: the common base of everything stored; a cast may only
    # name that class or one of its bases
    $pick = Lca $stores
    if ($pick) { foreach ($x in $casts) { if ((Chain $pick) -notcontains $x) { $pick = $null } } }
  } else {
    $ok = $true; foreach ($a in $casts) { foreach ($b in $casts) { if (-not (Related $a $b)) { $ok = $false } } }
    if ($ok) { $pick = $casts | Sort-Object { -(Chain $_).Count } | Select-Object -First 1 }   # most derived
  }
  if (-not $pick) { $conflict++; $confl += "$k : stored $($stores -join ', ') / cast $($casts -join ', ')"; continue }
  $kind, $owner, $at = $k -split '\|'
  $ev = (($v | Select-Object -First 4 | ForEach-Object { "$(if ($_.how -eq 'store') { 'stores a' } else { 'passed as this to a' }) $($_.cls) in $($_.where)" }) -join '; ') + $(if ($v.Count -gt 4) { "; +$($v.Count - 4) more" } else { '' })
  $out.Add("$kind`t$owner`t$at`t$pick`t$($v.Count)`t$ev"); $typed++
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\field_types.plan.tsv'), $out)
"planned: $typed ($(@($out | Where-Object { $_ -like 'struct*' }).Count) fields, $(@($out | Where-Object { $_ -like 'global*' }).Count) globals); conflicting votes left: $conflict"
$confl | Select-Object -First 10
