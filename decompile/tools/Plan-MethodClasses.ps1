# Finds the class of functions that take a `this` pointer but belong to no class (`void *this` in the export).
# Evidence: a call that passes the callee its object, where the object's class is known:
#   callee(this, ...)        inside a method of class S                 -> S
#   callee(pVar, ...)        pVar declared `S *pVar` in the calling function -> S
# The callee's class is the closest common base of all its votes (it runs on objects of all those classes).
# Callees whose votes have no common base are left alone. Propagates: a function given a class here counts as
# a method of that class for its own calls, repeated until nothing changes.
# Output: notes\classes\method_classes.plan.tsv (address, name, class, votes, round, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
function Tr($n) { if ($n -and $ren.ContainsKey($n)) { $ren[$n] } else { $n } }
$base = @{}; foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $base[(Tr $x.name)] = Tr $x.base }
function Chain($n) { $l = @(); $g = 0; while ($n -and $g++ -lt 30) { $l += $n; $n = $base[$n] }; $l }
function Lca($list) { $first = Chain $list[0]; foreach ($c0 in $first) { $all = $true; foreach ($x in $list) { if ((Chain $x) -notcontains $c0) { $all = $false } }; if ($all) { return $c0 } }; $null }

# functions: name, address, own class (from a typed this), untyped-this flag, body
$heads = [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
$fn = @(); $byName = @{}
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $c.Length }
  $body = $c.Substring($h.Index, $end - $h.Index)
  $own = [regex]::Match($body, '__thiscall\s+\w+::\S+\s*\(\s*(\w+) \*this\b')
  $untyped = $body -match '(?m)^[^\n/]*__thiscall\s+(?!\w+::)[\w~]+\s*\(\s*void \*this\b'
  $o = [pscustomobject]@{ name = $h.Groups[1].Value; addr = $h.Groups[2].Value; cls = $(if ($own.Success -and $base.ContainsKey($own.Groups[1].Value)) { $own.Groups[1].Value } else { $null }); untyped = $untyped; body = $body }
  $fn += $o
  if ($byName.ContainsKey($o.name)) { $byName[$o.name] = $null } else { $byName[$o.name] = $o }   # duplicates: unusable
}
# thunks call through the thunk name: map a thunk's name to the function it jumps to
foreach ($t in [regex]::Matches($c, '(?m)^// ---- (\S+) @ [0-9a-f]{8}  \(thunk\)\r?\n\r?\n/\* thunk: jumps to (?:\w+::)?(\S+) @ ([0-9a-f]{8})')) {
  $target = $fn | Where-Object addr -eq $t.Groups[3].Value | Select-Object -First 1
  if ($target -and -not $byName.ContainsKey($t.Groups[1].Value)) { $byName[$t.Groups[1].Value] = $target }
}
"functions with code: $($fn.Count), untyped this: $(@($fn | Where-Object untyped).Count)"
$assigned = @{}   # addr -> @{ cls; votes; round; ev }
$round = 0
do {
  $round++; $votes = @{}
  foreach ($f in $fn) {
    $S = if ($f.cls) { $f.cls } elseif ($assigned[$f.addr]) { $assigned[$f.addr].cls } else { $null }
    # objects whose class this function shows: declared S *v or S local_N (then &local_N), or cast to S when
    # passed to an S method (S::m((S *)v, ...) / S::m((S *)&local_N, ...)); a variable cast to two unrelated
    # classes is dropped
    $decl = @{}
    foreach ($d in [regex]::Matches($f.body, '(?m)^\s+(\w+) \*(\w+);')) { if ($base.ContainsKey($d.Groups[1].Value)) { $decl[$d.Groups[2].Value] = $d.Groups[1].Value } }
    foreach ($d in [regex]::Matches($f.body, '(?m)^\s+(\w+) (local_\w+);')) { if ($base.ContainsKey($d.Groups[1].Value)) { $decl['&' + $d.Groups[2].Value] = $d.Groups[1].Value } }
    $bad = @{}
    foreach ($m in [regex]::Matches($f.body, '\b(\w+)::~?\w+\s*\(\s*\((\w+) \*\)(&?\w+)\s*[,)]')) {
      $X = $m.Groups[2].Value; $v = $m.Groups[3].Value
      if ($m.Groups[1].Value -ne $X -or -not $base.ContainsKey($X) -or $v -eq 'this' -or $v -match '^&?(DAT_|g_)') { continue }
      if ($decl[$v] -and $decl[$v] -ne $X) { if (-not ((Chain $decl[$v]) -contains $X -or (Chain $X) -contains $decl[$v])) { $bad[$v] = 1 } elseif ((Chain $X).Count -gt (Chain $decl[$v]).Count) { $decl[$v] = $X } }
      elseif (-not $decl[$v]) { $decl[$v] = $X }
    }
    foreach ($v in $bad.Keys) { $decl.Remove($v) }
    foreach ($m in [regex]::Matches($f.body, '(?<![\w:.>])([A-Za-z_]\w*)\s*\(\s*(this|&?\w+)\s*[,)]')) {
      $callee = $byName[$m.Groups[1].Value]; if (-not $callee -or -not $callee.untyped -or $callee.addr -eq $f.addr) { continue }
      $arg = $m.Groups[2].Value
      $X = if ($arg -eq 'this') { $S } else { $decl[$arg] }
      if (-not $X) { continue }
      if (-not $votes[$callee.addr]) { $votes[$callee.addr] = [System.Collections.Generic.List[object]]::new() }
      $votes[$callee.addr].Add(@{ cls = $X; where = "$($f.name) @ $($f.addr)" })
    }
  }
  $new = 0
  foreach ($a in $votes.Keys) {
    $cl = @($votes[$a] | ForEach-Object { $_.cls } | Select-Object -Unique)
    $L = Lca $cl; if (-not $L) { continue }
    if ($assigned[$a] -and $assigned[$a].cls -eq $L) { continue }
    $ev = "called with a " + (($votes[$a] | Select-Object -First 3 | ForEach-Object { "$($_.cls) object from $($_.where)" }) -join '; ') + $(if ($votes[$a].Count -gt 3) { "; +$($votes[$a].Count - 3) more" } else { '' })
    $assigned[$a] = @{ cls = $L; votes = $votes[$a].Count; round = $round; ev = $ev; classes = ($cl -join ',') }; $new++
  }
  "round ${round}: $new assigned or changed (total $($assigned.Count))"
} while ($new -gt 0 -and $round -lt 12)
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`tname`tclass`tvotes`tround`tevidence")
foreach ($a in $assigned.Keys | Sort-Object) { $f = $fn | Where-Object addr -eq $a | Select-Object -First 1; $x = $assigned[$a]; $out.Add("$a`t$($f.name)`t$($x.cls)`t$($x.votes)`t$($x.round)`t$($x.ev)") }
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\method_classes.plan.tsv'), $out)
"planned: $($assigned.Count) of $(@($fn | Where-Object untyped).Count) untyped-this functions"
