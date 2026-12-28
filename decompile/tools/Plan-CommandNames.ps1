# Plans names for the bare script commands (PlaySound, InstallCursors, SubstituteFont, ...).
# The game registers each command as
#     functor = { vtable_Class_004c82f0, 0, handler };  registerCommand("Name", &functor);
# This finds every call of the registrar in the C export, takes the handler that was stored into the
# functor just before it, and writes notes\command_names.plan.tsv (address, class, name, evidence) for
# scripts\ApplyMethodNames.java with class "Command" (the handlers are plain functions; the namespace only
# groups them, like the RClass namespaces do for methods). Commands whose handler can't be read from
# the C are listed in notes\command_names.skipped.txt.
param(
  [string]$C = "$PSScriptRoot\..\output\5THAD32.EXE\5THAD32.EXE.c",
  [string]$Registrar = 'helper_str_SetUseEmbeddedAnimationCoordinates_str_Instal',
  [string]$Namespace = 'Command',
  [string]$OutDir = "$PSScriptRoot\..\notes",
  [string]$Exe = "$PSScriptRoot\..\..\HD\Win\5THAD32.EXE"   # names are read from here: Ghidra cuts s_ labels short
)
$ErrorActionPreference = 'Stop'
$C = (Resolve-Path $C).Path; $OutDir = (Resolve-Path $OutDir).Path
$exeBytes = [IO.File]::ReadAllBytes((Resolve-Path $Exe).Path)
function Read-CString([string]$va) {   # file offset = va - 0x400000 in this image
  $o = [Convert]::ToInt32($va, 16) - 0x400000; $e = $o
  while ($exeBytes[$e] -ne 0) { $e++ }
  [Text.Encoding]::ASCII.GetString($exeBytes, $o, $e - $o)
}
$text = [IO.File]::ReadAllText($C)
$fnAddr = @{}      # name -> non-thunk address (and thunk address as fallback)
$heads = [regex]::Matches($text, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
foreach ($h in $heads) {
  $n = $h.Groups[1].Value; $isThunk = $h.Groups[3].Value -match 'thunk'
  if (-not $fnAddr.ContainsKey($n) -or -not $isThunk) { if (-not ($fnAddr.ContainsKey("$n!real") -and $isThunk)) { $fnAddr[$n] = $h.Groups[2].Value } }
  if (-not $isThunk) { $fnAddr["$n!real"] = $h.Groups[2].Value }
}
function Get-Owner([int]$pos) {
  $o = $null; foreach ($h in $heads) { if ($h.Index -lt $pos) { $o = $h } else { break } }; $o
}
$rows = [System.Collections.Generic.List[object]]::new()
$skipped = [System.Collections.Generic.List[string]]::new()
$calls = [regex]::Matches($text, [regex]::Escape($Registrar) + '\s*\(\s*\(byte \*\)(\w+?)_([0-9a-f]{8}),\s*\(int \*\)&(\w+)\)')
foreach ($m in $calls) {
  $strSym = $m.Groups[1].Value; $functor = $m.Groups[3].Value
  $owner = Get-Owner $m.Index
  if ($owner.Groups[3].Value -match 'thunk') { continue }   # the thunk copy repeats the real body
  $cmd = Read-CString $m.Groups[2].Value
  if ($cmd -notmatch '^\w+$') { $skipped.Add("string at $($m.Groups[2].Value) is not a command name: '$cmd'"); continue }
  # look back a few lines for "<slot> = handler;" next to "<functor> = &vtable_Class_004c82f0;"
  $back = $text.Substring([Math]::Max(0, $m.Index - 600), [Math]::Min(600, $m.Index))
  $lines = $back -split "`n"
  $vt = [array]::FindLastIndex($lines, [Predicate[string]]{ param($l) $l -match "^\s*$functor = &vtable_Class_004c82f0;" })
  $handler = $null
  if ($vt -ge 1 -and $lines[$vt - 1] -match '^\s*\w+ = (\w+);') { $handler = $Matches[1] }
  if (-not $handler) { $skipped.Add("$cmd registered in $($owner.Groups[1].Value) @ $($owner.Groups[2].Value): handler not found"); continue }
  $addr = if ($fnAddr["$handler!real"]) { $fnAddr["$handler!real"] } else { $fnAddr[$handler] }
  if (-not $addr) { $skipped.Add("$cmd -> ${handler}: no such function"); continue }
  $rows.Add([pscustomobject]@{ address = $addr; class = $Namespace; name = $cmd; handler = $handler
    evidence = "handler of script command $cmd (registered in $($owner.Groups[1].Value) @ $($owner.Groups[2].Value))" })
}
# one function registered for several commands keeps them all in the evidence and the first name
$plan = [System.Collections.Generic.List[string]]::new(); $plan.Add("address`tclass`tname`tevidence")
foreach ($g in ($rows | Group-Object address | Sort-Object Name)) {
  $names = @($g.Group | ForEach-Object name | Select-Object -Unique)
  if ($names.Count -gt 1) { $skipped.Add("$($g.Name) $($g.Group[0].handler) handles several commands: $($names -join ', ') (named $($names[0]))") }
  $plan.Add("$($g.Name)`t$Namespace`t$($names[0])`t$(($g.Group | ForEach-Object evidence | Select-Object -Unique) -join '; ')")
}
# The shared helpers, checked by hand (README, "Bare script commands"); class "-" = global namespace.
$registrarAddr = $fnAddr["$Registrar!real"]
@(
  @('00482210','Script','nextArg','pops the next argument string of the running command (DAT_004d8acc); "" when none are left'),
  @($registrarAddr,'Script','registerCommand','copies the name and adds {name, functor} to the command list at 004d90c8; called by every registration below'),
  @('004a2a53','-','atoi','C runtime: calls atol'),
  @('004a29c8','-','atol','C runtime: skips spaces, reads a sign and decimal digits')
) | % { $plan.Add($_ -join "`t") }
foreach ($g in ($rows | Group-Object { ($_.evidence -split 'registered in ')[1] })) {
  if ($g.Name -notmatch '^(\S+) @ ([0-9a-f]{8})\)$') { continue }
  $regFn = $Matches[1]; $regAddr = $Matches[2]
  $cmds = @($g.Group | ForEach-Object name)
  if ($cmds.Count -lt 3) { continue }   # the InstallCursors one is a large startup function, not a table
  $kind = if ($cmds -match '^SetAnswer') { 'AnswerSound' } elseif ($cmds -contains 'PlaySound') { 'Sound' } else { 'General' }
  $plan.Add("$regAddr`tScript`tregister${kind}Commands`tregisters the script commands $($cmds -join ', ')")
}
[IO.File]::WriteAllLines("$OutDir\command_names.plan.tsv", $plan)

# Globals that a command only stores: "DAT_x = atoi(nextArg());" is the whole body.
$globals = [System.Collections.Generic.List[string]]::new(); $globals.Add("address`tname`tevidence")
foreach ($r in $rows) {
  $h = $heads | Where-Object { $_.Groups[2].Value -eq $r.address -and $_.Groups[3].Value -notmatch 'thunk' } | Select-Object -First 1
  $next = $heads | Where-Object { $_.Index -gt $h.Index } | Select-Object -First 1
  $body = $text.Substring($h.Index, $next.Index - $h.Index)
  $stmts = @([regex]::Matches($body, '(?m)^\s+[^/\s{}][^\n]*;\s*$') | ForEach-Object { $_.Value.Trim() } | Where-Object { $_ -notmatch '^\w[\w ]*\*?\s*\w+;$' -and $_ -ne 'return;' })
  if ($stmts.Count -eq 2 -and $stmts[0] -match '^(\w+) = helper_script_set_wsAutoLevelingA_FUN_00463eb0\(\);$' -and
      $stmts[1] -match ('^_?DAT_([0-9a-f]{8}) = call_RScenePort_play_addGlobalTimer_RSndWave_registerS\(' + $Matches[1] + '\);$')) {
    $n = $r.name -replace '^Set', ''
    $globals.Add("$($Matches[1])`tg_$($n.Substring(0,1).ToLower() + $n.Substring(1))`tset by script command $($r.name) (atoi of its argument)")
  }
}
$globals.Add("004d6c0c`tg_scriptFile`tFILE * opened by script command OpenFile, written by WriteToFile, closed by CloseFile")
[IO.File]::WriteAllLines("$OutDir\command_globals.plan.tsv", $globals)
[IO.File]::WriteAllLines("$OutDir\command_names.skipped.txt", $skipped)
"registrar calls: $($calls.Count); commands: $($rows.Count); functions: $($plan.Count - 1); globals: $($globals.Count - 1); skipped: $($skipped.Count)"
