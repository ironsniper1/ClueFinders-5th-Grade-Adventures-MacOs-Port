# Finds the class of an untyped `this` (void *this, function in no class) from the callback links the function
# builds around it. A link built in stack locals looks like
#     local_14 = &vtable_L;  local_10 = 0;  local_c = this;  local_8 = Fn;  local_4 = 0;
# (object 8 bytes above the vtable, the member function 12 bytes above). The link calls Fn on the object, so the
# object is a Fn's-class (or a subclass of it): Fn's class votes for `this`. A named link class OMLinkToObj<T>
# votes T. A member function of a class with subclasses does not vote (it may be inherited). Every vote in the function must agree, and the class must have a /classes structure (a known class).
# Output: notes\classes\link_methods.plan.tsv (address, name, class, votes, round, evidence) for ApplyMethodClasses.java
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$src = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$known = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $known[$r.new] = 1 }
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
$hasKids = @{}   # a member function of a class with subclasses may be inherited: it does not vote
foreach ($r in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { if ($r.name -notlike 'Class_*') { $known[$r.name] = 1 }; if ($r.base) { $b = if ($ren[$r.base]) { $ren[$r.base] } else { $r.base }; $hasKids[$b] = 1 } }
# where each function name is defined (unqualified name -> classes)
$defs = @{}
foreach ($m in [regex]::Matches($src, '(?m)^(?!\s|/)[^\n(]*?\b(?:([A-Za-z]\w*(?:<\w+>)?)::)?(~?\w+)\((?:[A-Za-z]\w*(?:<\w+>)? \*this|void \*this)?')) {
  $n = $m.Groups[2].Value; $c = $m.Groups[1].Value
  if (-not $defs[$n]) { $defs[$n] = @{} }; $defs[$n][$(if ($c) { $c } else { '-' })] = 1
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`tname`tclass`tvotes`tround`tevidence")
$conflict = 0
foreach ($m in [regex]::Matches($src, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(?!  \(thunk\))\r?\n(.*?)(?=^// ---- )')) {
  $body = $m.Groups[3].Value
  $nocm = [regex]::Replace($body, '(?s)/\*.*?\*/', '')
  if ($nocm -notmatch '(?m)^[^\n{]*?\b(?<!::)(\w+)\(void \*this') { continue }
  $fname = $Matches[1]
  $votes = @()
  foreach ($v in [regex]::Matches($nocm, '(?m)^\s*local_([0-9a-f]+) = &vtable_(\w+(?:<\w+>)?);')) {
    $base = [Convert]::ToInt32($v.Groups[1].Value, 16)
    $ob = 'local_{0:x}' -f ($base - 8); $fn = 'local_{0:x}' -f ($base - 12)
    # the nearest assignments to the object and function locals belong to this link (the locals are reused)
    $near = { param($rx) $best = $null; foreach ($x in [regex]::Matches($nocm, $rx)) { if (-not $best -or [Math]::Abs($x.Index - $v.Index) -lt [Math]::Abs($best.Index - $v.Index)) { $best = $x } }; $best }
    $o = & $near "(?m)^\s*$ob = (\w+);"
    if (-not $o -or $o.Groups[1].Value -ne 'this') { continue }
    $lk = $v.Groups[2].Value
    if ($lk -match '^OMLinkToObj<(\w+)>$') { $votes += "$($Matches[1])|link class $lk"; continue }
    $f = & $near "(?m)^\s*$fn = (?:\(\w+ \*\))?(?:(\w+(?:<\w+>)?)::)?(\w+);"
    if (-not $f) { continue }
    $cls = $f.Groups[1].Value; $nm = $f.Groups[2].Value
    if (-not $cls -and $defs[$nm] -and $defs[$nm].Count -eq 1) { $cls = @($defs[$nm].Keys)[0] }
    if ($cls -and $cls -ne '-' -and $cls -notlike 'Class_*' -and -not $hasKids[$cls]) { $votes += "$cls|member function $cls::$nm" }
  }
  if (-not $votes.Count) { continue }
  $classes = @($votes | ForEach-Object { ($_ -split '\|')[0] } | Select-Object -Unique)
  if ($classes.Count -ne 1) { $conflict++; continue }
  if (-not $known[$classes[0]]) { continue }
  $ev = (@($votes | ForEach-Object { ($_ -split '\|')[1] } | Select-Object -Unique | Select-Object -First 3) -join '; ')
  $out.Add("$($m.Groups[2].Value)`t$fname`t$($classes[0])`t$($votes.Count)`t1`tthis is the object of $($votes.Count) callback link(s) it builds: $ev")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\link_methods.plan.tsv'), $out)
"planned: $($out.Count - 1) functions; votes disagree in $conflict"
