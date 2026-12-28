<#
  Builds the 5th Grade script API catalogue for api-reference.html (adapted from cf4\decomp\tools\Build-ScriptApi.ps1).
  Sources:
    * how the 22 game scripts (..\scripts) and the launcher script (..\HD\LAUNCHER\mps\start.mps) use classes,
      members and bare commands (constructor statements give each variable's class);
    * notes\script_registrations.tsv: every class, property, method and event registered in 5THAD32.EXE,
      with setter/getter/handler addresses; notes\script_member_owners.tsv says which class each registration
      function belongs to (two have no class: they are assigned to the class the scripts use their members on);
    * notes\classes\classes.tsv: C++ base chain and object size;
    * notes\command_names.plan.tsv: bare-command handlers;
    * the C export: current Ghidra names of the handlers.
  Output: notes\script_api.json and notes\script_api.js (the same data as a script include, so the page works from file://).
#>
param([string] $Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
if (-not ('Cf4.MpsScript' -as [type])) {
  Add-Type -Path (Join-Path $PSScriptRoot 'MpsTool.cs'), (Join-Path $PSScriptRoot 'MpsCompiler.cs')
}
$cf5 = Split-Path $Root -Parent

# ---------- scripts
$scripts = New-Object System.Collections.Generic.List[object]
foreach ($f in Get-ChildItem (Join-Path $cf5 'scripts') -File -Filter *.mps | Sort-Object Name) { $scripts.Add(@($f.BaseName.ToUpper(), [Cf4.MpsScript]::Load($f.FullName), $false)) }
foreach ($f in Get-ChildItem (Join-Path $cf5 'HD\LAUNCHER\mps') -File -Filter *.mps) { $scripts.Add(@(("LAUNCHER\" + $f.BaseName.ToUpper()), [Cf4.MpsScript]::Load($f.FullName), $true)) }

function Base([string]$n) { if ($n -match '^([^.|]+)') { $Matches[1] } else { $n } }
$isClassToken = { param($s) $s -cmatch '^[A-Z][A-Za-z0-9]*$' -and $s -cmatch '[a-z]' }

$classes = @{}
$commands = @{}
$scriptAdded = New-Object System.Collections.Generic.HashSet[string]   # properties made with add*Property
function Get-Class($c) {
  if (-not $classes.ContainsKey($c)) { $classes[$c] = @{ ctorArgs = @{}; members = @{}; count = 0; ex = $null; scripts = @{}; launcherOnly = $true } }
  $classes[$c]
}
function Note($bag, [string]$kind, [int]$nargs, [string]$example, [string]$script, [bool]$launcher) {
  if (-not $bag.ContainsKey($kind)) { $bag[$kind] = @{ args = @{}; count = 0; ex = @(); scripts = @{}; game = 0 } }
  $e = $bag[$kind]; $e.count++; $e.args[[string]$nargs] = 1 + [int]$e.args[[string]$nargs]; $e.scripts[$script] = 1
  if (-not $launcher) { $e.game++ }
  if ($e.ex.Count -lt 3 -and $e.ex -notcontains $example) { $e.ex += $example }
}

# variables constructed in one script and used in others (gWorldPort, port ...): unambiguous ones are shared
$globalClass = @{}
foreach ($pair in $scripts) {
  $s = $pair[1]
  foreach ($ins in $s.Code) {
    if ($ins.Op -ne 0x12) { continue }
    $w = $s.Statement($ins.Arg); if ($w.Count -lt 2) { continue }
    $rhs = $s.Sym($w[1])
    if (& $isClassToken $rhs) {
      $v = Base ($s.Sym($w[0]))
      if (-not $globalClass.ContainsKey($v)) { $globalClass[$v] = $rhs } elseif ($globalClass[$v] -ne $rhs) { $globalClass[$v] = '*' }
    }
  }
}

foreach ($pair in $scripts) {
  $sname = $pair[0]; $s = $pair[1]; $launcher = $pair[2]
  $varClass = @{}
  foreach ($k in $globalClass.Keys) { if ($globalClass[$k] -ne '*') { $varClass[$k] = $globalClass[$k] } }
  foreach ($ins in $s.Code) {
    if ($ins.Op -ne 0x12) { continue }
    $w = $s.Statement($ins.Arg); if ($w.Count -lt 2) { continue }
    $rhs = $s.Sym($w[1])
    if (& $isClassToken $rhs) {
      $v = Base ($s.Sym($w[0])); $varClass[$v] = $rhs
      $c = Get-Class $rhs; $c.count++; $c.scripts[$sname] = 1; if (-not $launcher) { $c.launcherOnly = $false }
      $nargs = $w.Count - 2; if ($w.Count -eq 3 -and $w[1] -eq $w[2]) { $nargs = 0 }
      $c.ctorArgs[[string]$nargs] = 1 + [int]$c.ctorArgs[[string]$nargs]
      $txt = ($s.Sym($w[0])) + '=' + (($w | Select-Object -Skip 1 | ForEach-Object { $s.Sym($_) }) -join ' ')
      if ($nargs -eq 0) { $txt = $s.Sym($w[0]) + '=' + $rhs }
      if (-not $c.ex -or (-not $launcher -and $c.exLauncher)) { $c.ex = $txt; $c.exLauncher = $launcher }
    }
  }
  foreach ($ins in $s.Code) {
    $kind = switch ($ins.Op) { 0x23 { 'set' } 0x24 { 'get' } 0x28 { 'play' } 0x15 { 'cmd' } default { $null } }
    if (-not $kind) { continue }
    $w = $s.Statement($ins.Arg); if ($w.Count -lt 1) { continue }
    $toks = @($w | ForEach-Object { $s.Sym($_) })
    if ($kind -eq 'cmd') {
      $name = $toks[0]
      if (-not $commands.ContainsKey($name)) { $commands[$name] = @{} }
      Note $commands[$name] 'cmd' ($toks.Count - 1) ($toks -join ' ') $sname $launcher
      continue
    }
    if ($toks.Count -lt 2) { continue }
    $obj = Base $toks[0]
    $member = $toks[1].Trim('"')
    if ($kind -eq 'play' -and $member -match '^add(Global)?(Int|String)Property$' -and $toks.Count -ge 3) { [void]$scriptAdded.Add($toks[2].Trim('"')) }
    $cls = if ($varClass.ContainsKey($obj)) { $varClass[$obj] } else { '?' }
    $c = Get-Class $cls
    if (-not $c.members.ContainsKey($member)) { $c.members[$member] = @{} }
    Note $c.members[$member] $kind ($toks.Count - 2) ("$kind " + ($toks -join ' ')) $sname $launcher
  }
}

# ---------- current Ghidra names of functions, from the C export (address -> Class::name)
$cText = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$fnName = @{}
$heads = [regex]::Matches($cText, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; $short = $h.Groups[1].Value; $addr = $h.Groups[2].Value
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $cText.Length }
  $blk = $cText.Substring($h.Index, [Math]::Min(1500, $end - $h.Index))
  $q = [regex]::Match($blk, '(\w+)::' + [regex]::Escape($short) + '\(')
  $name = if ($q.Success) { $q.Groups[1].Value + '::' + $short } else { $short }
  if (-not $fnName.ContainsKey($addr) -or $h.Groups[3].Value -notmatch 'thunk') { $fnName[$addr] = $name }
}
function FnName($a) { if (-not $a) { return $null }; $n = $fnName[$a.ToLower()]; if ($n) { $n } else { "FUN_$a" } }

# ---------- C++ classes (MsvcClasses.java)
# classes renamed later from the engine DLLs (tools\Plan-EngineNames.ps1): Class_004cb6b4 is OMTrinket, ...
$engineCls = @{}
$ecp = Join-Path $Root 'notes\engine_match\classes.plan.tsv'
if (Test-Path $ecp) { foreach ($r in Import-Csv $ecp -Delimiter "`t") { $engineCls[$r.old] = $r.new } }
function Get-EngineClass([string]$n) { if ($n -and $engineCls.ContainsKey($n)) { $engineCls[$n] } else { $n } }
$cpp = @{}
foreach ($r in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") {
  $cpp[(Get-EngineClass $r.name)] = @{ size = [int]$r.size; base = (Get-EngineClass $r.base); vtable = $r.vtable }
}
function Get-Chain($n) {
  $c = @(); $cur = $n
  for ($i = 0; $i -lt 12; $i++) { $r = $cpp[$cur]; if (-not $r -or -not $r.base) { break }; $cur = $r.base; $c += $cur }
  $c
}

# ---------- registrations
$owners = @{}
foreach ($r in Import-Csv (Join-Path $Root 'notes\script_member_owners.tsv') -Delimiter "`t") { $owners[$r.Func] = (Get-EngineClass $r.Class) }
$regs = Import-Csv (Join-Path $Root 'notes\script_registrations.tsv') -Delimiter "`t"
$factory = @{}
foreach ($r in $regs | Where-Object Kind -eq 'class') { $factory[$r.Name] = $r.Handler }
$ownerNote = @{}
foreach ($g in $regs | Where-Object Kind -ne 'class' | Group-Object Func) {
  if ($owners[$g.Name]) { continue }
  # no class: take the class whose script objects use these members most
  # no class: place it in every class whose script objects use at least two of its members
  # (or the single best one), and say so
  $votes = @{}
  foreach ($r in $g.Group) { foreach ($cn in $classes.Keys) { if ($cn -ne '?' -and $classes[$cn].members.ContainsKey($r.Name)) { $votes[$cn] = 1 + [int]$votes[$cn] } } }
  $sorted = @($votes.GetEnumerator() | Sort-Object Value -Descending)
  $pick = @($sorted | Where-Object { $_.Value -ge 2 }); if (-not $pick.Count -and $sorted.Count) { $pick = @($sorted[0]) }
  if ($pick.Count) {
    $owners[$g.Name] = @($pick | ForEach-Object Key)
    $ownerNote[$g.Name] = "registered by $(FnName $g.Name), which has no C++ class; shown in " + (($pick | ForEach-Object { "$($_.Key) (scripts use $($_.Value) of its $($g.Count) members there)" }) -join ' and ')
  }
}
$bind = @{}   # class -> member -> @{ kind; handlers; note }
foreach ($r in $regs | Where-Object Kind -ne 'class') {
  foreach ($cls in @($owners[$r.Func])) {
  if (-not $cls) { continue }
  if (-not $bind.ContainsKey($cls)) { $bind[$cls] = @{} }
  $hs = @()
  switch ($r.Kind) {
    'property' { if ($r.Setter -match '^[0-9a-f]{8}$') { $hs += [ordered]@{ kind = 'set'; fn = (FnName $r.Setter); addr = $r.Setter } }
                 if ($r.Getter -match '^[0-9a-f]{8}$') { $hs += [ordered]@{ kind = 'get'; fn = (FnName $r.Getter); addr = $r.Getter } } }
    'method'   { if ($r.Handler -match '^[0-9a-f]{8}$') { $hs += [ordered]@{ kind = 'play'; fn = (FnName $r.Handler); addr = $r.Handler } } }
    'flag'     { $hs += [ordered]@{ kind = 'event' } }
  }
  $bind[$cls][$r.Name] = @{ kind = $r.Kind; h = $hs; note = $ownerNote[$r.Func] }
  }
}

# ---------- second registration mechanism: member objects built in place
#   Class_004cb5c0(this, name, setterFunctor, getterFunctor)  property
#   Class_004cb588(this, name)                                 event
#   Class_004cb5d4(this, name, functor)                        method-like (place, offset)
# The trinket base Class_004cb6b4 registers x, y, z, visible, touchy, movable, width, height ... this way
# (its registerScriptMembers is vtable slot 3, 00485fb0). The name is read through the PTR_ in the exe.
$exe = [IO.File]::ReadAllBytes((Join-Path $cf5 'HD\Win\5THAD32.EXE'))
function Read-CStr([uint32]$va) { $o = [int]($va - 0x400000); $e = $o; while ($exe[$e] -ne 0) { $e++ }; [Text.Encoding]::ASCII.GetString($exe, $o, $e - $o) }
$slot3 = @{}   # function address -> class whose vtable slot 3 it is
$curCls = $null
foreach ($l in Get-Content (Join-Path $Root 'notes\classes\vtables.txt')) {
  if ($l -match '^(\S+) vtable=') { $curCls = Get-EngineClass $Matches[1] }
  elseif ($curCls -and $l -notmatch '\(inherited\)' -and $l -match '^\s+\[ ?3\] .* @ ([0-9a-f]{8})') { $slot3[$Matches[1]] = @($slot3[$Matches[1]]) + $curCls | Where-Object { $_ } }
}
# a body shared by several vtables (identical functions folded by the linker) goes to the class that
# most classes inherit from
$heirs = @{}
foreach ($n in $cpp.Keys) { foreach ($b in Get-Chain $n) { $heirs[$b] = 1 + [int]$heirs[$b] } }
foreach ($k in @($slot3.Keys)) { $slot3[$k] = @($slot3[$k] | Sort-Object { -[int]$heirs[$_] })[0] }
# (after the engine names: OMScriptableObject::sobAddDataProperty / sobAddEventProperty / sobAddMethodProperty)
$kinds = @{ 'Class_004cb5c0::ctor_or_dtor' = 'property'; 'Class_004cb588::ctor_or_dtor' = 'flag'; 'Class_004cb5d4::ctor_or_dtor' = 'method'
  'OMScriptableObject::sobAddDataProperty' = 'property'; 'OMScriptableObject::sobAddEventProperty' = 'flag'; 'OMScriptableObject::sobAddMethodProperty' = 'method' }
$ms = [regex]::Matches($cText, '((?:Class_004cb5c0|Class_004cb588|Class_004cb5d4)::ctor_or_dtor|(?<![\w:])(?:OMScriptableObject::)?sobAdd(?:Data|Event|Method)Property)\s*\(\s*(?:\([\w *]+\))?\s*(?:this|&this->super_\w+),\s*PTR_(?:s_\w+?_|DAT_)([0-9a-f]{8})([^;]*)\)\s*;')
$j = 0; $second = 0
foreach ($m in $ms) {
  while ($j + 1 -lt $heads.Count -and $heads[$j + 1].Index -lt $m.Index) { $j++ }
  $h = $heads[$j]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $fa = $h.Groups[2].Value
  $owner = $slot3[$fa]
  if (-not $owner) { $q = $fnName[$fa]; if ($q -match '^(\w+)::') { $owner = $Matches[1] } }
  if (-not $owner) { continue }
  $ptr = [Convert]::ToUInt32($m.Groups[2].Value, 16)
  $name = Read-CStr ([BitConverter]::ToUInt32($exe, [int]($ptr - 0x400000)))
  if ($name -notmatch '^\w+$') { continue }
  $kind = $kinds[$(if ($m.Groups[1].Value -like 'sobAdd*') { 'OMScriptableObject::' + $m.Groups[1].Value } else { $m.Groups[1].Value })]
  $hs = @()
  if ($kind -eq 'flag') { $hs += [ordered]@{ kind = 'event' } }
  else {
    # "piVar1 = Class_004cb6a0::ctor_or_dtor(&local,this,FN,0);" just before, passed as setter / getter
    $before = $cText.Substring([Math]::Max(0, $m.Index - 200), [Math]::Min(200, $m.Index))
    $f = [regex]::Match($before, '(\w+) = \(int \*\)[\w:]+\([^,]+,this,(\w+),0\);\s*$')
    $args2 = @($m.Groups[3].Value -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    if (-not $f.Success) {
      # links built in place: "local_14.field_0x10 = sobSetX; ... sobAddDataProperty(&this->super_X,PTR_..,(int *)&local_14,(int *)&local_28)"
      $wide = $cText.Substring([Math]::Max(0, $m.Index - 1500), [Math]::Min(1500, $m.Index))
      $want = if ($kind -eq 'method') { @(0) } else { @(0, 1) }
      foreach ($pi in $want) {
        if ($pi -ge $args2.Count -or $args2[$pi] -notmatch '&(\w+)') { continue }
        $v = $Matches[1]
        $last = [regex]::Matches($wide, "\b$v\.field_0x(?:c|10) = (?:\(\w+ \*\))?(\w+);") | Where-Object { $_.Groups[1].Value -ne '0x0' } | Select-Object -Last 1
        if (-not $last) { continue }
        $fn = $last.Groups[1].Value
        $fa2 = ($heads | Where-Object { $_.Groups[1].Value -eq $fn -and $_.Groups[3].Value -notmatch 'thunk' } | Select-Object -First 1).Groups[2].Value
        $hk = if ($kind -eq 'method') { 'play' } elseif ($pi -eq 0) { 'set' } else { 'get' }
        $hs += [ordered]@{ kind = $hk; fn = $(if ($fa2) { FnName $fa2 } else { $fn }); addr = $fa2 }
      }
    }
    if ($f.Success) {
      $fn = $f.Groups[2].Value; $fa2 = ($heads | Where-Object { $_.Groups[1].Value -eq $fn -and $_.Groups[3].Value -notmatch 'thunk' } | Select-Object -First 1).Groups[2].Value
      $pos = [array]::FindIndex($args2, [Predicate[string]]{ param($a) $a -match "\b$($f.Groups[1].Value)\b" })
      $hk = if ($kind -eq 'method') { 'play' } elseif ($pos -eq 0) { 'set' } else { 'get' }
      $hs += [ordered]@{ kind = $hk; fn = $(if ($fa2) { FnName $fa2 } else { $fn }); addr = $fa2 }
    }
  }
  if (-not $bind.ContainsKey($owner)) { $bind[$owner] = @{} }
  if (-not $bind[$owner].ContainsKey($name)) {
    $bind[$owner][$name] = @{ kind = $kind; h = $hs; note = "registered with $($m.Groups[1].Value -replace '::ctor_or_dtor$', '') in $(FnName $fa)" }
    $second++
  }
}

"member objects: $($ms.Count) calls, $second members added"

# ---------- every engine registration call, now that the engine names are known
# OMScriptableObject::sobAdd{Data,Event,Method}Property(obj, name, link[, link]) in any form: the name as s_x_<addr>,
# DAT_<addr> (a short string Ghidra left as data: "add", "F6", "text") or PTR_..._<addr>; links as a stack
# record (local_14 with the function in local_8 / local_4, i.e. 0xc / 0x10 below) or a struct (local.field_0xc).
# Adds only members the passes above did not find. The owner is the class of the calling function.
function Read-Name([string]$a) {
  if ($a -match 'PTR_\w*?([0-9a-f]{8})\b') { $p = [Convert]::ToUInt32($Matches[1], 16); return Read-CStr ([BitConverter]::ToUInt32($exe, [int]($p - 0x400000))) }
  if ($a -match '(?:s_\w+?_|DAT_)([0-9a-f]{8})\b') { return Read-CStr ([Convert]::ToUInt32($Matches[1], 16)) }
  $null
}
function Off-Of([string]$v) { if ($v -match '_([0-9a-f]+)$') { [Convert]::ToInt32($Matches[1], 16) } else { $null } }
$third = 0; $thirdCalls = 0; $thirdNoOwner = 0
for ($hi = 0; $hi -lt $heads.Count; $hi++) {
  $h = $heads[$hi]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($hi + 1 -lt $heads.Count) { $heads[$hi + 1].Index } else { $cText.Length }
  $body = $cText.Substring($h.Index, $end - $h.Index)
  if ($body -notmatch 'sobAdd(Data|Event|Method)Property') { continue }
  $fa = $h.Groups[2].Value
  $owner = $slot3[$fa]
  if (-not $owner) { $q = $fnName[$fa]; if ($q -match '^(\w+)::') { $owner = Get-EngineClass $Matches[1] } }
  $stmts = [regex]::Matches($body, '(?s)(\w+)(?:\.field_0x([0-9a-f]+))? = (?:\([\w *]+\))?(\w+|\w+::~?\w+);|((?<![\w:])(?:OMScriptableObject::)?sobAdd(Data|Event|Method)Property\s*\((.*?)\)\s*;)')
  $slot = @{}
  foreach ($s in $stmts) {
    if ($s.Groups[1].Success) {
      $v = $s.Groups[3].Value
      $key = if ($s.Groups[2].Success) { "$($s.Groups[1].Value).$([Convert]::ToInt32($s.Groups[2].Value, 16))" } else { $o = Off-Of $s.Groups[1].Value; if ($null -eq $o) { continue }; "@$o" }
      $slot[$key] = $v; continue
    }
    $thirdCalls++
    if (-not $owner) { $thirdNoOwner++; continue }
    $kind = @{ Data = 'property'; Event = 'flag'; Method = 'method' }[$s.Groups[5].Value]
    $args3 = @($s.Groups[6].Value -split ',' | ForEach-Object { $_.Trim() })
    if ($args3.Count -lt 2) { continue }
    $name = Read-Name $args3[1]
    if (-not $name -or $name -notmatch '^\w+$') { continue }
    if ($bind.ContainsKey($owner) -and $bind[$owner].ContainsKey($name)) { continue }
    $linkFn = {
      param($a)
      if ($a -notmatch '&(\w+)') { return $null }
      $v = $Matches[1]
      foreach ($d in 0xc, 0x10) { $f = $slot["$v.$d"]; if ($f -and $f -notmatch '^(0x0|0)$') { return $f } }
      $base = Off-Of $v; if ($null -eq $base) { return $null }
      foreach ($d in 0xc, 0x10) { $f = $slot["@$($base - $d)"]; if ($f -and $f -notmatch '^(0x0|0)$') { return $f } }
      $null
    }
    $hs = @()
    $addH = { param($fn, $k) if (-not $fn) { return }; $fa2 = ($heads | Where-Object { $_.Groups[1].Value -eq ($fn -replace '^\w+::', '') -and $_.Groups[3].Value -notmatch 'thunk' } | Select-Object -First 1).Groups[2].Value; [ordered]@{ kind = $k; fn = $(if ($fa2) { FnName $fa2 } else { $fn }); addr = $fa2 } }
    switch ($kind) {
      'flag' { $hs += [ordered]@{ kind = 'event' } }
      'method' { $x = & $addH (& $linkFn $args3[2]) 'play'; if ($x) { $hs += $x } }
      'property' { $x = & $addH (& $linkFn $args3[2]) 'set'; if ($x) { $hs += $x }; if ($args3.Count -gt 3) { $x = & $addH (& $linkFn $args3[3]) 'get'; if ($x) { $hs += $x } } }
    }
    if (-not $bind.ContainsKey($owner)) { $bind[$owner] = @{} }
    $bind[$owner][$name] = @{ kind = $kind; h = $hs; note = "registered with sobAdd$($s.Groups[5].Value)Property in $(FnName $fa) (found once the engine names were known)" }
    $third++
  }
}
"engine registration calls: $thirdCalls, $third members added ($thirdNoOwner calls in functions without a class)"

# ---------- members that exist without a registration
# key events: the key-code-to-name function (the one that turns 0xe814 into "F6") names one event per key;
# run-time properties: C++ code creates them by name with OMScriptableObject::sobSet(obj, "name", ...) or
# Class_004ca8bc's constructor (a property object added to a list).
$dynamic = @{}   # member name -> @{ kind; where }
$keyFn = $null
for ($hi = 0; $hi -lt $heads.Count; $hi++) {
  $h = $heads[$hi]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($hi + 1 -lt $heads.Count) { $heads[$hi + 1].Index } else { $cText.Length }
  $body = $cText.Substring($h.Index, $end - $h.Index)
  if (-not $keyFn -and $body -match 'case 0xe814:') {
    $keyFn = $h.Groups[2].Value
    foreach ($x in [regex]::Matches($body, '(?:&DAT_|s_\w+?_)([0-9a-f]{8})\b')) {
      $n = Read-CStr ([Convert]::ToUInt32($x.Groups[1].Value, 16))
      if ($n -match '^\w+$' -and -not $dynamic.ContainsKey($n)) { $dynamic[$n] = @{ kind = 'key'; where = "key-name table in $(FnName $keyFn) @ $keyFn" } }
    }
  }
  foreach ($x in [regex]::Matches($body, '(?:sobSet\s*\([^,]+,\s*(?:\([\w *]+\))?|Class_004ca8bc::ctor_or_dtor\(\w+,)(?:s_\w+?_|&?DAT_)([0-9a-f]{8})\b')) {
    $n = Read-CStr ([Convert]::ToUInt32($x.Groups[1].Value, 16))
    if ($n -match '^\w+$' -and -not $dynamic.ContainsKey($n)) { $dynamic[$n] = @{ kind = 'runtime'; where = "created at run time in $(FnName $h.Groups[2].Value) @ $($h.Groups[2].Value)" } }
  }
}
"members without a registration: $(@($dynamic.Values | Where-Object kind -eq 'key').Count) key names, $(@($dynamic.Values | Where-Object kind -eq 'runtime').Count) run-time properties"

# ---------- launcher binaries: registrations found by tools\Plan-LauncherNames.ps1, names from their C exports
$lBind = @{}      # class -> member -> @{ binary; kind; h }
$lFactory = @{}   # class -> @{ binary; fn; addr }
$lCmd = @{}       # command -> @{ binary; fn; addr; sym }
foreach ($bin in 'TLCLauncher.exe', 'TLCLLShelldll.dll') {
  $regPath = Join-Path $Root "notes\launcher\$bin.registrations.tsv"
  if (-not (Test-Path $regPath)) { continue }
  $lc = [IO.File]::ReadAllText((Join-Path $Root "output\$bin\$bin.c"))
  $lName = @{}
  $hs = [regex]::Matches($lc, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
  for ($i = 0; $i -lt $hs.Count; $i++) {
    $h = $hs[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
    $len = [Math]::Min(700, $(if ($i + 1 -lt $hs.Count) { $hs[$i + 1].Index } else { $lc.Length }) - $h.Index)
    $m = [regex]::Match($lc.Substring($h.Index, $len), '(?m)^(?!/\*)[^\n]*?\b(\w+::~?' + [regex]::Escape($h.Groups[1].Value) + ')\s*\(')
    $lName[$h.Groups[2].Value] = $(if ($m.Success) { $m.Groups[1].Value } else { $h.Groups[1].Value })
  }
  $lFn = { param($a, $sym) if ($a) { [ordered]@{ fn = $(if ($lName[$a]) { $lName[$a] } else { "FUN_$a" }); addr = $a; binary = $bin } } elseif ($sym) { [ordered]@{ fn = $sym; addr = $null; binary = 'imported' } } else { $null } }
  $owner = @{}
  $planPath = Join-Path $Root "notes\launcher\$bin.names.plan.tsv"
  if (Test-Path $planPath) { foreach ($p in Import-Csv $planPath -Delimiter "`t") { if ($p.name -eq 'registerScriptMembers') { $owner[$p.address] = $p.class } } }
  foreach ($r in Import-Csv $regPath -Delimiter "`t") {
    switch ($r.kind) {
      'class' { $lFactory[$r.name] = & $lFn $r.handler $r.sym; continue }
      'command' { $lCmd[$r.name] = & $lFn $r.handler $r.sym; continue }
    }
    $cls = if ($r.owner) { $r.owner } else { $owner[$r.fn] }
    if (-not $cls -or -not $r.name) { continue }
    if (-not $lBind.ContainsKey($cls)) { $lBind[$cls] = @{} }
    $syms = @($r.sym -split ' / ')
    $hh = @()
    if ($r.kind -eq 'method') { $x = & $lFn $r.handler $syms[0]; if ($x) { $x.kind = 'play'; $hh += $x } }
    if ($r.kind -eq 'property') {
      $x = & $lFn $r.setter $syms[0]; if ($x) { $x.kind = 'set'; $hh += $x }
      $x = & $lFn $r.getter $(if ($syms.Count -gt 1) { $syms[1] }); if ($x) { $x.kind = 'get'; $hh += $x }
    }
    $lBind[$cls][$r.name] = @{ binary = $bin; kind = $r.kind; h = $hh; via = $(if ($lName[$r.fn]) { $lName[$r.fn] } else { "FUN_$($r.fn)" }) }
  }
}
foreach ($k in $lBind.Keys) { if (-not $classes.ContainsKey($k)) { [void](Get-Class $k); $classes[$k].launcherOnly = $true; $classes[$k].count = 0 } }
foreach ($k in $lFactory.Keys) { if (-not $classes.ContainsKey($k)) { [void](Get-Class $k); $classes[$k].launcherOnly = $true; $classes[$k].count = 0 } }

# ---------- emit JSON
$out = [ordered]@{ generated = (Get-Date).ToString('yyyy-MM-dd'); scripts = $scripts.Count; gameScripts = @($scripts | Where-Object { -not $_[2] }).Count; classes = @(); commands = @() }
$allClassNames = New-Object System.Collections.Generic.HashSet[string]
foreach ($n in $classes.Keys) { [void]$allClassNames.Add($n) }
foreach ($n in $factory.Keys) { [void]$allClassNames.Add($n) }
foreach ($cls in ($allClassNames | Sort-Object)) {
  $c = if ($classes.ContainsKey($cls)) { $classes[$cls] } else { @{ ctorArgs = @{}; members = @{}; count = 0; ex = $null; scripts = @{}; launcherOnly = $false } }
  $chain = @(Get-Chain $cls)
  $own = @{}
  foreach ($k in @($cls) + $chain) {
    if (-not $bind.ContainsKey($k)) { continue }
    foreach ($m in $bind[$k].Keys) { if (-not $own.ContainsKey($m)) { $own[$m] = @{ from = $k; b = $bind[$k][$m] } } }
  }
  $names = New-Object System.Collections.Generic.HashSet[string]
  foreach ($n in $c.members.Keys) { [void]$names.Add($n) }
  foreach ($n in $own.Keys) { [void]$names.Add($n) }
  $lOwn = if ($lBind.ContainsKey($cls)) { $lBind[$cls] } else { @{} }
  foreach ($n in $lOwn.Keys) { [void]$names.Add($n) }
  $mem = @()
  foreach ($n in ($names | Sort-Object)) {
    $uses = @()
    if ($c.members.ContainsKey($n)) {
      foreach ($k in 'set', 'get', 'play') {
        if (-not $c.members[$n].ContainsKey($k)) { continue }
        $e = $c.members[$n][$k]
        $uses += [ordered]@{ kind = $k; count = $e.count; args = @($e.args.Keys | Sort-Object { [int]$_ } | ForEach-Object { [int]$_ }); examples = $e.ex; scripts = $e.scripts.Count }
      }
    }
    $o = $own[$n]
    # not registered, but created by the scripts (add*Property) or built from a computed name ("x"+i, x.i)
    $lo = $lOwn[$n]
    $scriptDefined = (-not $o) -and (-not $lo) -and ($scriptAdded.Contains($n) -or $n -match '["+]|\.')
    $dyn = if (-not $o -and -not $scriptDefined -and $dynamic.ContainsKey($n)) { [ordered]@{ kind = $dynamic[$n].kind; where = $dynamic[$n].where } } else { $null }
    $mem += [ordered]@{ name = $n; registered = [bool]$o; scriptDefined = $scriptDefined; regKind = $(if ($o) { $o.b.kind } else { $null }); uses = $uses
      handlers = $(if ($o) { @($o.b.h) } else { $null }); definedIn = $(if ($o) { $o.from } else { $null }); note = $(if ($o) { $o.b.note } else { $null })
      dynamic = $dyn; launcher = $(if ($lo) { [ordered]@{ binary = $lo.binary; kind = $lo.kind; via = $lo.via; handlers = @($lo.h) } } else { $null }) }
  }
  $info = $cpp[$cls]
  $out.classes += [ordered]@{ name = $cls; bases = $chain; size = $(if ($info -and $info.size -gt 0) { '0x{0:x}' -f $info.size } else { $null })
    vtable = $(if ($info) { $info.vtable } else { $null }); registered = [bool]$factory.ContainsKey($cls); factory = (FnName $factory[$cls])
    constructed = $c.count; ctorArgs = @($c.ctorArgs.Keys | Sort-Object { [int]$_ } | ForEach-Object { [int]$_ }); example = $c.ex
    scripts = $c.scripts.Count; launcherOnly = [bool]($c.launcherOnly -and -not $factory.ContainsKey($cls) -and ($c.count -gt 0 -or $lFactory.ContainsKey($cls) -or $lBind.ContainsKey($cls)))
    launcherFactory = $lFactory[$cls]; members = $mem }
}
$cmdHandlers = @{}
foreach ($r in Import-Csv (Join-Path $Root 'notes\command_names.plan.tsv') -Delimiter "`t") { if ($r.class -eq 'Command') { $cmdHandlers[$r.name] = $r.address } }
$cmdNames = New-Object System.Collections.Generic.HashSet[string]
foreach ($n in $commands.Keys) { [void]$cmdNames.Add($n) }
foreach ($n in $cmdHandlers.Keys) { [void]$cmdNames.Add($n) }
foreach ($n in $lCmd.Keys) { [void]$cmdNames.Add($n) }
foreach ($n in ($cmdNames | Sort-Object)) {
  $e = if ($commands.ContainsKey($n)) { $commands[$n]['cmd'] } else { $null }
  $a = $cmdHandlers[$n]
  $out.commands += [ordered]@{ name = $n; count = $(if ($e) { $e.count } else { 0 }); args = $(if ($e) { @($e.args.Keys | Sort-Object { [int]$_ } | ForEach-Object { [int]$_ }) } else { @() })
    examples = $(if ($e) { $e.ex } else { @() }); scripts = $(if ($e) { $e.scripts.Count } else { 0 })
    handler = $(if ($a) { [ordered]@{ fn = (FnName $a); addr = $a } } else { $null }); launcherOnly = [bool](-not $a -and (($e -and $e.game -eq 0) -or $lCmd.ContainsKey($n)))
    launcherHandler = $lCmd[$n] }
}
$json = $out | ConvertTo-Json -Depth 8 -Compress
[IO.File]::WriteAllText((Join-Path $Root 'notes\script_api.json'), $json)
[IO.File]::WriteAllText((Join-Path $Root 'notes\script_api.js'), "window.SCRIPT_API=$json;")
$reg = @($out.classes | Where-Object registered)
"classes: {0} (registered in 5THAD32.EXE: {1}, launcher only: {2}), members: {3} (registered {4}, used {5}), commands: {6} (with handler {7}, launcher only {8}), json {9:N0} KB" -f `
  $out.classes.Count, $reg.Count, @($out.classes | Where-Object launcherOnly).Count,
  ($out.classes | ForEach-Object { $_.members.Count } | Measure-Object -Sum).Sum,
  ($out.classes | ForEach-Object { @($_.members | Where-Object registered).Count } | Measure-Object -Sum).Sum,
  ($out.classes | ForEach-Object { @($_.members | Where-Object { $_.uses.Count }).Count } | Measure-Object -Sum).Sum,
  $out.commands.Count, @($out.commands | Where-Object handler).Count, @($out.commands | Where-Object launcherOnly).Count, ($json.Length / 1KB)
foreach ($k in $ownerNote.Keys) { "  " + $ownerNote[$k] }
