<#
  Plans names for the 5th Grade script engine from its registration calls (5THAD32.EXE, MSVC 6).
  Reads a decompiled C export and writes:
    notes\script_registrations.tsv   every class / member registration found
    notes\script_names.plan.tsv      entry, name, evidence  (input for scripts\ApplyScriptNames.java)

  Registration helpers (found by reading the code):
    FUN_004828c0(&classDesc, "RClass", factory)          class
    FUN_00483650(this, "member", setterRec, getterRec)    property (either record may be 0)
    FUN_004837f0(this, "member", methodRec)               play method
    FUN_004839c0(this, "member")                          flag with no handler
  A handler record is a local struct { adapter vtable, 0, handler }; the handler sits 8 bytes above
  the struct start, so "&local_c" pairs with the assignment to "local_4".

  Which class a member-registration function belongs to is not in the program (no RTTI). It is taken
  from the 4th Grade script API (cf4\decomp\notes\script_api.json): the 5th Grade class whose 4th Grade
  member list overlaps most, if the overlap is clear. Otherwise the function keeps a neutral name
  (members_<first member>) and its handlers are named script_<member>.

  Usage: .\Plan-ScriptNames.ps1 [-C ..\output\5THAD32.EXE\5THAD32.EXE.c]
#>
param(
  # must be an export from before the names were applied: the planner reads FUN_/LAB_ addresses
  # (made from ghidra_backup_before_scriptnames)
  [string] $C   = (Join-Path (Split-Path $PSScriptRoot -Parent) 'output\5THAD32.EXE\prenames\5THAD32.EXE.c'),
  [string] $Exe = (Join-Path (Split-Path $PSScriptRoot -Parent) 'bin\5THAD32.EXE'),
  [string] $Api = "$env:CF4_DECOMP\notes\script_api.json",
  [string] $Out = (Join-Path (Split-Path $PSScriptRoot -Parent) 'notes')
)
$ErrorActionPreference = 'Stop'
# .NET file APIs resolve relative paths against the process directory, not $PWD
foreach ($v in 'C', 'Exe', 'Api', 'Out') { Set-Variable $v $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath((Get-Variable $v -ValueOnly)) }
New-Item -ItemType Directory -Force $Out | Out-Null
$bytes = [IO.File]::ReadAllBytes($Exe)
# .text/.rdata/.data have file offset == RVA in this exe (checked: raw pointer == virtual address)
function Get-CString([uint32]$va) {
  $o = [int]($va - 0x400000); $e = $o
  while ($e -lt $bytes.Length -and $bytes[$e] -ne 0) { $e++ }
  [Text.Encoding]::GetEncoding(28591).GetString($bytes, $o, $e - $o)
}

$text = [IO.File]::ReadAllText($C)
$funcs = [regex]::Split($text, '(?m)^// ---- ')
$rows = New-Object System.Collections.Generic.List[object]
$baseCall = @{}
$assignRx = [regex]'(?m)^\s*(\w+) = (?:\(code \*\))?&?(?:LAB|FUN|thunk_FUN)_([0-9a-f]{8});'
# local_4 = (code *)0x0;  /  local_8 = 0;   clears a slot, so a handler from an earlier record is not reused
$zeroRx   = [regex]'(?m)^\s*(\w+) = (?:\([^)]*\))?(?:0x0|0);'
$callRx   = [regex]'FUN_(004828c0|00483650|004837f0|004839c0)\(([^;]*)\);'
$strRx    = [regex]'^s_\w*?_([0-9a-f]{8})$'
# pppuVar3 = &local_14;  (record pointer kept in a temp)
$aliasRx  = [regex]'(?m)^\s*(\w+) = &(\w+);'
# piVar1 = (int *)thunk_FUN_0040edd0(&local_28,param_1,thunk_FUN_0040ea70,0);  (record built by a helper)
$buildRx  = [regex]'(?m)^\s*(\w+) = (?:\([^)]*\))?(?:thunk_)?FUN_[0-9a-f]{8}\(&\w+,param_1,(?:\([^)]*\))?&?(?:LAB|FUN|thunk_FUN)_([0-9a-f]{8})[,)]'
foreach ($f in $funcs) {
  $m = [regex]::Match($f, '^(\S+) @ ([0-9a-f]{8})')
  if (-not $m.Success) { continue }
  $fname = $m.Groups[1].Value; $faddr = $m.Groups[2].Value
  # the export prints a thunk with its target's body; the target itself is listed too
  if ($fname -like 'thunk_*') { continue }
  $vars = @{}
  # base class: a registration function first calls its base's one with the same this
  $bm = [regex]::Match($f, '(?m)^\s+(?:thunk_)?FUN_([0-9a-f]{8})\(param_1\);')
  $firstReg = $callRx.Match($f)
  if ($bm.Success -and $firstReg.Success -and $bm.Index -lt $firstReg.Index) { $baseCall[$faddr] = $bm.Groups[1].Value }
  # walk assignments and calls in source order
  $events = @()
  foreach ($a in $assignRx.Matches($f)) { $events += [pscustomobject]@{ Pos = $a.Index; Kind = 'set'; M = $a } }
  foreach ($k in $callRx.Matches($f))   { $events += [pscustomobject]@{ Pos = $k.Index; Kind = 'call'; M = $k } }
  foreach ($k in $aliasRx.Matches($f))  { $events += [pscustomobject]@{ Pos = $k.Index; Kind = 'alias'; M = $k } }
  foreach ($k in $zeroRx.Matches($f))   { $events += [pscustomobject]@{ Pos = $k.Index; Kind = 'zero'; M = $k } }
  foreach ($k in $buildRx.Matches($f))  { $events += [pscustomobject]@{ Pos = $k.Index; Kind = 'built'; M = $k } }
  $alias = @{}; $built = @{}
  foreach ($ev in ($events | Sort-Object Pos)) {
    if ($ev.Kind -eq 'set') { $vars[$ev.M.Groups[1].Value] = $ev.M.Groups[2].Value; continue }
    if ($ev.Kind -eq 'zero') { $vars.Remove($ev.M.Groups[1].Value); continue }
    if ($ev.Kind -eq 'alias') { $alias[$ev.M.Groups[1].Value] = $ev.M.Groups[2].Value; $built.Remove($ev.M.Groups[1].Value); continue }
    if ($ev.Kind -eq 'built') { $built[$ev.M.Groups[1].Value] = $ev.M.Groups[2].Value; $alias.Remove($ev.M.Groups[1].Value); continue }
    $helper = $ev.M.Groups[1].Value
    $args = $ev.M.Groups[2].Value -split ',' | ForEach-Object { ($_ -replace '\((int|undefined4|void) \*\)', '').Trim() }
    $sm = $strRx.Match($args[1])
    if (-not $sm.Success) { continue }
    $strVa = [Convert]::ToUInt32($sm.Groups[1].Value, 16)
    $name = Get-CString $strVa
    $handler = {
      param($arg)
      if ($built.ContainsKey($arg)) { return $built[$arg] }
      if ($alias.ContainsKey($arg)) { $arg = '&' + $alias[$arg] }
      $am = [regex]::Match($arg, '^&(\w+?)_([0-9a-f]+)$')
      if ($am.Success) {
        # three record shapes: { vtbl, 0, handler } (handler at +8), { vtbl, 0, this, handler, 0 } (+0xc)
        # and { vtbl, 0, this, 0, handler } (+0x10); the slot holding a code address is the handler
        foreach ($d in 8, 0xc, 0x10) {
          $want = '{0:x}' -f ([Convert]::ToInt32($am.Groups[2].Value, 16) - $d)
          foreach ($k in @($vars.Keys)) { if ($k -match "^[a-zA-Z]+_$want$") { return $vars[$k] } }
        }
        return '?'
      }
      # a direct code address; for thunk_FUN_x (an incremental-link jump stub) the real function x is named
      $dm = [regex]::Match($arg, '^&?(?:LAB|FUN|thunk_FUN)_([0-9a-f]{8})$')
      if ($dm.Success) { return $dm.Groups[1].Value }
      if ($arg -eq '0x0') { return '' }
      return '?'
    }
    switch ($helper) {
      '004828c0' { $rows.Add([pscustomobject]@{ Func = $faddr; FuncName = $fname; Kind = 'class'; Name = $name; Str = '{0:x8}' -f $strVa; Setter = ''; Getter = ''; Handler = (& $handler $args[2]) }) }
      '00483650' { $rows.Add([pscustomobject]@{ Func = $faddr; FuncName = $fname; Kind = 'property'; Name = $name; Str = '{0:x8}' -f $strVa; Setter = (& $handler $args[2]); Getter = (& $handler $args[3]); Handler = '' }) }
      '004837f0' { $rows.Add([pscustomobject]@{ Func = $faddr; FuncName = $fname; Kind = 'method'; Name = $name; Str = '{0:x8}' -f $strVa; Setter = ''; Getter = ''; Handler = (& $handler $args[2]) }) }
      '004839c0' { $rows.Add([pscustomobject]@{ Func = $faddr; FuncName = $fname; Kind = 'flag'; Name = $name; Str = '{0:x8}' -f $strVa; Setter = ''; Getter = ''; Handler = '' }) }
    }
  }
}
$rows | Export-Csv (Join-Path $Out 'script_registrations.tsv') -Delimiter "`t" -NoTypeInformation

# ---- which class does each member-registration function belong to?
$classes5 = @($rows | Where-Object Kind -eq 'class' | ForEach-Object Name | Sort-Object -Unique)
$apiJson = Get-Content $Api -Raw | ConvertFrom-Json   # not "$api": PowerShell names ignore case and $Api is a [string]
$cf4Members = @{}
foreach ($cl in $apiJson.classes) { if ($cl.name -and $cl.name -ne '?') { $cf4Members[$cl.name] = @($cl.members | ForEach-Object name) } }
$owner = @{}
$own = @{}
foreach ($g in ($rows | Where-Object { $_.Kind -ne 'class' } | Group-Object Func)) { $own[$g.Name] = @($g.Group | ForEach-Object Name) }
# full member list = own members + the base chain's (4th Grade lists include inherited members)
function Get-AllMembers([string]$fa, [int]$depth = 0) {
  $r = @($own[$fa])
  if ($depth -lt 12 -and $baseCall.ContainsKey($fa) -and $own.ContainsKey($baseCall[$fa])) { $r += Get-AllMembers $baseCall[$fa] ($depth + 1) }
  $r | Sort-Object -Unique
}
$cands = New-Object System.Collections.Generic.List[object]
foreach ($fa in $own.Keys) {
  $all = @(Get-AllMembers $fa)
  foreach ($cn in $classes5) {
    if (-not $cf4Members.ContainsKey($cn)) { continue }
    $hit = @($all | Where-Object { $cf4Members[$cn] -contains $_ }).Count
    $ownHit = @($own[$fa] | Where-Object { $cf4Members[$cn] -contains $_ }).Count
    $union = @($all + $cf4Members[$cn] | Sort-Object -Unique).Count
    if ($ownHit -gt 0) { $cands.Add([pscustomobject]@{ Func = $fa; Class = $cn; Hit = $hit; OwnHit = $ownHit; Score = $hit / $union }) }
  }
}
# greedy one-to-one assignment, best score first; a pair must share at least 40% of the larger list
$takenF = @{}; $takenC = @{}
foreach ($cd in ($cands | Sort-Object Score -Descending)) {
  if ($takenF.ContainsKey($cd.Func) -or $takenC.ContainsKey($cd.Class) -or $cd.Score -lt 0.4) { continue }
  $owner[$cd.Func] = $cd.Class; $takenF[$cd.Func] = 1; $takenC[$cd.Class] = 1
}
$how = @{}; foreach ($k in $owner.Keys) { $how[$k] = '4th Grade member list' }

# second, independent clue: MSVC keeps one source file's strings together, so a class's name string sits
# just below the strings of the members it registers. Strings shared with other files (the linker merges
# identical ones) sit lower, so the highest member string is used. Proximity = nearest class-name string
# at or below it, within 0x400 bytes.
$classStr = @($rows | Where-Object Kind -eq 'class' | ForEach-Object { [pscustomobject]@{ N = $_.Name; A = [Convert]::ToUInt32($_.Str, 16) } } | Sort-Object A)
$near = @{}
foreach ($g in ($rows | Where-Object { $_.Kind -ne 'class' } | Group-Object Func)) {
  $hi = [uint32](($g.Group | ForEach-Object { [Convert]::ToUInt32($_.Str, 16) } | Measure-Object -Maximum).Maximum)
  $c0 = $classStr | Where-Object { $_.A -le $hi } | Select-Object -Last 1
  if ($c0 -and ($hi - $c0.A) -le 0x400) { $near[$g.Name] = [pscustomobject]@{ Class = $c0.N; Gap = $hi - $c0.A } }
}
# where several functions are nearest to the same class: the one with the best 4th Grade score for it,
# else the smallest gap
foreach ($grp in ($near.GetEnumerator() | Group-Object { $_.Value.Class })) {
  $cn = $grp.Name
  if ($takenC.ContainsKey($cn)) {
    foreach ($e in $grp.Group) { if ($owner[$e.Key] -eq $cn) { $how[$e.Key] = '4th Grade member list + string placement' } }
    continue
  }
  $free = @($grp.Group | Where-Object { -not $takenF.ContainsKey($_.Key) })
  if (-not $free) { continue }
  $pick = $free | Sort-Object @{ e = { $k = $_.Key; $s = ($cands | Where-Object { $_.Func -eq $k -and $_.Class -eq $cn } | Select-Object -First 1).Score; if ($s) { -$s } else { 0 } } }, @{ e = { $_.Value.Gap } } | Select-Object -First 1
  $owner[$pick.Key] = $cn; $takenF[$pick.Key] = 1; $takenC[$cn] = 1; $how[$pick.Key] = 'string placement'
}
# strongest clue, when scripts\MsvcClasses.java has run: vtable slot 3 is the class's own
# registerScriptMembers (a class that adds no members has a one-jump forwarder there instead). The
# vtable's class comes from factory -> constructor -> vtable store, so this overrides the clues above.
$vtFile = Join-Path $Out 'classes\vtables.txt'
if (Test-Path $vtFile) {
  $cur = $null
  foreach ($x in Get-Content $vtFile) {
    if ($x -match '^(\S+) vtable=(\w+)') { $cur = $Matches[1]; continue }
    if ($x -notmatch '^\s+\[\s*3\] \S+( +\(inherited\))? @ (\w+)' -or $Matches[1]) { continue }
    $va = [Convert]::ToUInt32($Matches[2], 16); $o = [int]($va - 0x400000)
    $t = if ($bytes[$o] -eq 0xE9) { '{0:x8}' -f ($va + 5 + [BitConverter]::ToInt32($bytes, $o + 1)) } else { '{0:x8}' -f $va }
    # a forwarder jumps to the base's function: that one belongs to the base, not to this class
    if ($bytes[$o] -eq 0xE9 -and -not $own.ContainsKey(('{0:x8}' -f $va))) {
      # ILT stub -> real function; check whether the real function is itself a forwarder (JMP)
      $ro = [int]([Convert]::ToUInt32($t, 16) - 0x400000)
      if ($bytes[$ro] -eq 0xE9) { continue }
    }
    if (-not $own.ContainsKey($t)) { continue }
    if ($owner[$t] -ne $cur) { $how[$t] = "vtable slot 3 of $cur" + $(if ($owner[$t]) { " (was $($owner[$t]) by $($how[$t]))" } else { '' }) }
    else { $how[$t] = "$($how[$t]) + vtable slot 3" }
    $owner[$t] = $cur
  }
}
$report = foreach ($fa in ($own.Keys | Sort-Object)) {
  $best = $cands | Where-Object Func -eq $fa | Sort-Object Score -Descending | Select-Object -First 3
  [pscustomobject]@{ Func = $fa; Members = $own[$fa].Count; All = @(Get-AllMembers $fa).Count; Base = $baseCall[$fa]; Class = $owner[$fa]; How = $how[$fa]
    Near = $(if ($near[$fa]) { '{0} -0x{1:x}' -f $near[$fa].Class, $near[$fa].Gap } else { '' })
    Best = ($best | ForEach-Object { '{0} {1}/{2:N2}' -f $_.Class, $_.Hit, $_.Score }) -join '; '; First = $own[$fa][0] }
}
$report | Export-Csv (Join-Path $Out 'script_member_owners.tsv') -Delimiter "`t" -NoTypeInformation

# ---- plan
$plan = New-Object System.Collections.Generic.List[string]
$plan.Add("entry`tname`tevidence")
# collect every use of each address first: a handler shared by several members (often a no-op or a
# generic getter) is named after the first one with "_and_N_more", and its evidence lists them all
$uses = [ordered]@{}
function Add-Plan($addr, $name, $ev) {
  if (-not $addr -or $addr -eq '?') { return }
  if (-not $uses.Contains($addr)) { $uses[$addr] = New-Object System.Collections.Generic.List[object] }
  $uses[$addr].Add([pscustomobject]@{ Name = $name; Ev = $ev })
}
foreach ($r in $rows) {
  if ($r.Kind -eq 'class') { Add-Plan $r.Handler "$($r.Name)::factory" "3rd argument of the class registration for `"$($r.Name)`""; continue }
  $cls = $owner[$r.Func]
  $pre = if ($cls) { "${cls}::" } else { 'script_' }
  switch ($r.Kind) {
    'property' {
      Add-Plan $r.Setter "${pre}set_$($r.Name)" "setter of script property `"$($r.Name)`" (registered in $($r.FuncName))"
      Add-Plan $r.Getter "${pre}get_$($r.Name)" "getter of script property `"$($r.Name)`" (registered in $($r.FuncName))"
    }
    'method' { Add-Plan $r.Handler "${pre}play_$($r.Name)" "handler of script method `"$($r.Name)`" (registered in $($r.FuncName))" }
  }
}
foreach ($g in ($rows | Where-Object { $_.Kind -ne 'class' } | Group-Object Func)) {
  $cls = $owner[$g.Name]
  $nm = if ($cls) { "${cls}::registerScriptMembers" } else { "registerScriptMembers_$($g.Group[0].Name)" }
  Add-Plan $g.Name $nm "registers $($g.Count) script members ($((@($g.Group | Select-Object -First 4 | ForEach-Object Name)) -join ', ')...)"
}
$shared = 0
foreach ($k in $uses.Keys) {
  $u = $uses[$k]
  if ($u.Count -eq 1) { $plan.Add("$k`t$($u[0].Name)`t$($u[0].Ev)"); continue }
  $shared++
  $names = @($u | ForEach-Object Name | Select-Object -Unique)
  $nm = if ($names.Count -eq 1) { $names[0] } else { "$($names[0])_and_$($names.Count - 1)_more" }
  $plan.Add("$k`t$nm`tshared by $($names.Count) script members: $($names -join ', ')")
}
[IO.File]::WriteAllLines((Join-Path $Out 'script_names.plan.tsv'), $plan)
[pscustomobject]@{
  Classes = $classes5.Count; MemberFunctions = $report.Count; WithClass = @($report | Where-Object Class).Count
  Properties = @($rows | Where-Object Kind -eq 'property').Count; Methods = @($rows | Where-Object Kind -eq 'method').Count
  Flags = @($rows | Where-Object Kind -eq 'flag').Count; UnresolvedHandlers = @($rows | Where-Object { $_.Setter -eq '?' -or $_.Getter -eq '?' -or $_.Handler -eq '?' }).Count
  SharedHandlers = $shared; PlanRows = $plan.Count - 1
}
