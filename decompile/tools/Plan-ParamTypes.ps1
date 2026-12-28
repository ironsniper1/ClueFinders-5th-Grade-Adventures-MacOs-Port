# Types function parameters from what every caller passes. For a parameter that is still untyped
# (int, uint, undefined4, void * ...), each call site whose argument in that position is an object of a known
# class is a vote:  `this` in a method of S -> S;  a variable declared `S *v` -> S;  `&local_N` declared
# `S local_N` -> S. A call site passing anything else (0, a number, an untyped value) does not vote, but a
# literal non-zero number or a string disqualifies the parameter (it is not always an object).
# A parameter is typed only when EVERY call site votes, so a generic helper called with many kinds of values is not.
# The parameter gets the closest common base of the votes; no common base -> left alone.
# For __thiscall methods of a class the first printed argument is `this`, so argument k+1 is param k.
# Output: notes\classes\param_types.plan.tsv (address, function, param index (1-based, without this), type, votes, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [int]$MinVotes = 1)
$ErrorActionPreference = 'Stop'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
function Tr($n) { if ($n -and $ren.ContainsKey($n)) { $ren[$n] } else { $n } }
$base = @{}; foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $base[(Tr $x.name)] = Tr $x.base }
function Chain($n) { $l = @(); $g = 0; while ($n -and $g++ -lt 30) { $l += $n; $n = $base[$n] }; $l }
function Lca($list) { $first = Chain $list[0]; foreach ($c0 in $first) { $all = $true; foreach ($x in $list) { if ((Chain $x) -notcontains $c0) { $all = $false } }; if ($all) { return $c0 } }; $null }
function Split-Args([string]$s) {
  $out = @(); $d = 0; $cur = ''
  foreach ($ch in $s.ToCharArray()) { if ($ch -eq '(') { $d++ } elseif ($ch -eq ')') { $d-- }; if ($ch -eq ',' -and $d -eq 0) { $out += $cur.Trim(); $cur = '' } else { $cur += $ch } }
  if ($cur.Trim()) { $out += $cur.Trim() }; $out
}
$untypedRx = '^(?:int|uint|undefined\d?|undefined\d? \*|void \*|int \*|uint \*|long|ulong|dword)$'
# functions: full call name (Class::name or name), signature params
$heads = [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
$fn = @(); $byCall = @{}
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $c.Length }
  $body = $c.Substring($h.Index, $end - $h.Index)
  $sig = [regex]::Match($body, '(?ms)^(?!/[*/])[^\n{]*?\b((?:\w+::)?~?\w+)\s*\(([^)]*)\)\s*\{')
  if (-not $sig.Success) { continue }
  $call = $sig.Groups[1].Value
  $ps = @(Split-Args $sig.Groups[2].Value | Where-Object { $_ -and $_ -ne 'void' } | ForEach-Object { if ($_ -match '^(.*?)\s*\b(\w+)$') { [pscustomobject]@{ type = ($Matches[1] -replace '\s+\*', ' *').Trim(); name = $Matches[2] } } })
  $isThis = $ps.Count -and $ps[0].name -eq 'this'
  $o = [pscustomobject]@{ name = $h.Groups[1].Value; call = $call; addr = $h.Groups[2].Value; params = $ps; thisFirst = $isThis; body = $body }
  $fn += $o
  if ($byCall.ContainsKey($call)) { $byCall[$call] = $null } else { $byCall[$call] = $o }
}
foreach ($t in [regex]::Matches($c, '(?m)^// ---- (\S+) @ [0-9a-f]{8}  \(thunk\)\r?\n\r?\n/\* thunk: jumps to (\S+) @ ([0-9a-f]{8})')) {
  $target = $fn | Where-Object addr -eq $t.Groups[3].Value | Select-Object -First 1
  if ($target -and -not $byCall.ContainsKey($t.Groups[1].Value)) { $byCall[$t.Groups[1].Value] = $target }
}
$votes = @{}; $dq = @{}; $calls = @{}
foreach ($f in $fn) {
  $selfT = if ($f.thisFirst -and $f.params[0].type -match '^(\w+) \*$' -and $base.ContainsKey($Matches[1])) { $Matches[1] } else { $null }
  $decl = @{}
  foreach ($d in [regex]::Matches($f.body, '(?m)^\s+(\w+) \*(\w+);')) { if ($base.ContainsKey($d.Groups[1].Value)) { $decl[$d.Groups[2].Value] = $d.Groups[1].Value } }
  foreach ($d in [regex]::Matches($f.body, '(?m)^\s+(\w+) (local_\w+);')) { if ($base.ContainsKey($d.Groups[1].Value)) { $decl['&' + $d.Groups[2].Value] = $d.Groups[1].Value } }
  foreach ($p in $f.params) { if ($p.type -match '^(\w+) \*$' -and $base.ContainsKey($Matches[1])) { $decl[$p.name] = $Matches[1] } }
  if ($selfT) { $decl['this'] = $selfT }
  # calls: name( ... ) with balanced parentheses
  # code only: after the signature's opening brace, without comments (plates mention names with parentheses)
  $code = [regex]::Replace($f.body.Substring([Math]::Max(0, $f.body.IndexOf('{'))), '(?s)/\*.*?\*/', '')
  foreach ($m in [regex]::Matches($code, '(?<![\w.>])((?:\w+::)?~?\w+)\s*\(')) {
    $callee = $byCall[$m.Groups[1].Value]; if (-not $callee -or -not $callee.params.Count) { continue }
    $st = $m.Index + $m.Length; $d = 1; $j = $st
    while ($j -lt $code.Length -and $d -gt 0) { $ch = $code[$j]; if ($ch -eq '(') { $d++ } elseif ($ch -eq ')') { $d-- }; $j++ }
    if ($d -ne 0) { continue }
    $args = @(Split-Args $code.Substring($st, $j - $st - 1))
    $shift = 0   # printed args line up with the callee's declared params, this included
    for ($k = 0; $k -lt [Math]::Min($args.Count, $callee.params.Count); $k++) {
      $p = $callee.params[$k]; if ($p.name -eq 'this') { continue }
      if ($p.type -notmatch $untypedRx) { continue }
      $a = $args[$k] -replace '\s+', ' '
      $key = "$($callee.addr)|$k"; $calls[$key]++
      if ($a -match '^(?:\([\w *]+\))?(-?0x[0-9a-f]+|-?\d+)$' -and $Matches[1] -notmatch '^0x0$|^0$') { $dq[$key] = 1; continue }
      if ($a -match '^(?:\([\w *]+\))?(s_\w+|"|&?DAT_)') { $dq[$key] = 1; continue }
      $X = $decl[$a]
      if (-not $X -and $a -match '^\((\w+) \*\)(&?\w+)$' -and $base.ContainsKey($Matches[1]) -and $decl[$Matches[2]]) { $X = $decl[$Matches[2]] }
      if (-not $X) { continue }
      if (-not $votes[$key]) { $votes[$key] = [System.Collections.Generic.List[object]]::new() }
      $votes[$key].Add(@{ cls = $X; where = "$($f.name) @ $($f.addr)" })
    }
  }
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`tfunction`tparam`ttype`tvotes`tevidence")
$n = 0; $nolca = 0; $dqn = 0; $partial = 0
foreach ($key in $votes.Keys | Sort-Object) {
  if ($dq[$key]) { $dqn++; continue }
  $v = $votes[$key]; if ($v.Count -lt $MinVotes) { continue }
  if ($v.Count -ne $calls[$key]) { $partial++; continue }   # every call site must pass a known object
  $cl = @($v | ForEach-Object { $_.cls } | Select-Object -Unique); $L = Lca $cl
  if (-not $L) { $nolca++; continue }
  $addr, $k = $key -split '\|'; $callee = $fn | Where-Object addr -eq $addr | Select-Object -First 1
  $idx = [int]$k + 1 - $(if ($callee.thisFirst) { 1 } else { 0 })
  $ev = "passed a " + (($v | Select-Object -First 3 | ForEach-Object { "$($_.cls) by $($_.where)" }) -join '; ') + $(if ($v.Count -gt 3) { "; +$($v.Count - 3) more" } else { '' })
  $out.Add("$addr`t$($callee.call)`t$idx`t$L`t$($v.Count)`t$ev"); $n++
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\param_types.plan.tsv'), $out)
"functions parsed: $($fn.Count); parameters planned: $n (every call site passes a known object); some callers pass untyped values: $partial; no common base: $nolca; disqualified (also given numbers/strings): $dqn"
