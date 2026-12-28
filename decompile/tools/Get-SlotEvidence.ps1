<#
  Derives virtual-slot meanings from the decompiled script handlers (notes\handlers_all.c, produced by
  DumpByName.java match:::get_/set_/play_). Patterns:
    set_X: atoi(arg) passed to exactly one object vtable call      -> slot = SetX
    get_X: sprintf of exactly one object vtable call's result       -> slot = GetX (IsX for is*/can* members)
    play_X: body is (almost) only one object vtable call           -> slot = X
  Generic slots are named explicitly (see $Known). Output: notes\slot_evidence.tsv (class, slot, meaning, from)
  plus a conflict report.
#>
param([string] $Root = (Split-Path $PSScriptRoot -Parent))
$t = Get-Content (Join-Path $Root 'notes\handlers_all.c') -Raw
$Known = @{ 0x18 = 'Redraw'; 0x44 = 'GetBounds'; 0x74 = 'SetVisible' }   # verified by reading (notes\ENGINE_LABELS.md)
function Cap($s) { $s.Substring(0, 1).ToUpper() + $s.Substring(1) }
$ev = New-Object System.Collections.Generic.List[object]
foreach ($m in [regex]::Matches($t, '(?s)// ===== (\S+)::(get|set|play)_(\w+) @ (\w+)\r?\n(.*?)(?=// =====|// pattern|\z)')) {
  $cls = $m.Groups[1].Value; $kind = $m.Groups[2].Value; $mem = $m.Groups[3].Value; $body = $m.Groups[5].Value
  $calls = @([regex]::Matches($body, '\(\*\*\(code \*\*\)\(\*\(?(?:int \*)?\)?param_\d+ \+ (0x[0-9a-f]+|\d+)\)\)') | ForEach-Object {
      $v = $_.Groups[1].Value; if ($v -like '0x*') { [Convert]::ToInt32($v.Substring(2), 16) } else { [int]$v } })
  foreach ($c in ($calls | Sort-Object -Unique)) { if ($Known.ContainsKey($c)) { $ev.Add([pscustomobject]@{ Cls = $cls; Slot = $c; Meaning = $Known[$c]; From = "$kind`_$mem (generic)" }) } }
  $specific = @($calls | Where-Object { -not $Known.ContainsKey($_) } | Sort-Object -Unique)
  if ($specific.Count -ne 1) { continue }
  $s = $specific[0]
  $otherCalls = ([regex]::Matches($body, '\w+\(') | Where-Object { $_.Value -notmatch '^(rtl_atoi|rtl_sprintf|return|if|while|code)\(' }).Count
  $meaning = $null
  switch ($kind) {
    'set'  { if ($body -match 'rtl_atoi') { $meaning = 'Set' + (Cap $mem) } }
    'get'  { if ($body -match 'rtl_sprintf') { $meaning = $(if ($mem -match '^(is|can|has|are)[A-Z]') { Cap $mem } else { 'Get' + (Cap $mem) }) } }
    'play' { if ($otherCalls -le 1) { $meaning = Cap $mem } }
  }
  if ($meaning) { $ev.Add([pscustomobject]@{ Cls = $cls; Slot = $s; Meaning = $meaning; From = "$kind`_$mem" }) }
}
$ev | Sort-Object Cls, Slot -Unique | Export-Csv (Join-Path $Root 'notes\slot_evidence.tsv') -Delimiter "`t" -NoTypeInformation
"evidence rows: {0}" -f $ev.Count
$ev | Group-Object { '{0}|0x{1:X}' -f $_.Cls, $_.Slot } | Where-Object { ($_.Group.Meaning | Sort-Object -Unique).Count -gt 1 } | ForEach-Object {
  "CONFLICT {0}: {1}" -f $_.Name, (($_.Group | ForEach-Object { "$($_.Meaning) ($($_.From))" }) -join '; ') }
