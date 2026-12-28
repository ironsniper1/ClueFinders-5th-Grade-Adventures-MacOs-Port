<#
  Plans field names for the recovered class structures of 5THAD32.EXE from the script property handlers.
  A getter "Class::get_<p>" that reads exactly one field of this, or a setter "Class::set_<p>" that
  stores into exactly one field of this, names that field <p>. A field reached through a base
  ("(this->super_A).super_B.field_0x10") belongs to the innermost base (B).
  Reads the C export made after RecoverStructsMsvc.java, writes notes\classes\field_names.plan.tsv
  (struct, offset, name, evidence) and prints what it skipped.
  Usage: .\Plan-FieldNames.ps1 [-C ..\output\5THAD32.EXE\5THAD32.EXE.c]
#>
param(
  [string] $C   = (Join-Path (Split-Path $PSScriptRoot -Parent) 'output\5THAD32.EXE\5THAD32.EXE.c'),
  [string] $Out = (Join-Path (Split-Path $PSScriptRoot -Parent) 'notes\classes\field_names.plan.tsv')
)
$text = [IO.File]::ReadAllText($C)
$chunks = $text -split '(?m)^// ---- '
$fieldRx = [regex]'((?:\(?this->(?:super_\w+\)?\.?)*)|this->)field_0x([0-9a-f]+)'
$votes = @{}   # "struct|offset" -> list of [name, kind, func]
$skipped = [System.Collections.Generic.List[string]]::new()
foreach ($ch in $chunks) {
  if ($ch -notmatch '^(\S+) @ ([0-9a-f]{8})(.*)') { continue }
  $fname = $Matches[1]; $addr = $Matches[2]; $rest = $Matches[3]
  if ($rest -match 'thunk') { continue }
  if ($ch -notmatch '(\w+)::(get|set)_(\w+)\((\w+) \*this') { continue }
  $cls = $Matches[1]; $kind = $Matches[2]; $prop = $Matches[3]
  $body = $ch.Substring($ch.IndexOf('{'))
  # field references, with the struct that owns them
  $refs = @{}
  foreach ($m in $fieldRx.Matches($body)) {
    $chain = $m.Groups[1].Value
    $owner = $cls
    $supers = [regex]::Matches($chain, 'super_(\w+)')
    if ($supers.Count) { $owner = $supers[$supers.Count - 1].Groups[1].Value }
    $refs["$owner|$($m.Groups[2].Value)"] = 1
  }
  if ($kind -eq 'set') {
    # only stores count for a setter
    $stores = @{}
    foreach ($m in [regex]::Matches($body, '((?:\(?this->(?:super_\w+\)?\.?)*)|this->)field_0x([0-9a-f]+) = ')) {
      $chain = $m.Groups[1].Value; $owner = $cls
      $supers = [regex]::Matches($chain, 'super_(\w+)')
      if ($supers.Count) { $owner = $supers[$supers.Count - 1].Groups[1].Value }
      $stores["$owner|$($m.Groups[2].Value)"] = 1
    }
    $refs = $stores
  }
  if ($refs.Count -ne 1) { if ($refs.Count -gt 1) { $skipped.Add("$addr $cls::${kind}_$prop touches $($refs.Count) fields") }; continue }
  $k = @($refs.Keys)[0]
  if (-not $votes[$k]) { $votes[$k] = [System.Collections.Generic.List[object]]::new() }
  $votes[$k].Add([pscustomobject]@{ Name = $prop; Kind = $kind; Func = "$cls::${kind}_$prop @ $addr" })
}

# ---- pass 2: handlers that go through an accessor helper
#   setter: v = convert(this, param_1); helper(this, v); return;   helper stores its value in one field
#   getter: v = helper(this); store(param_1, &DAT_x, v); return;    helper returns one field
# A field found inside the helper is recorded against the handler's class with its offset from the start
# of the object (all bases sit at offset 0); ApplyFieldNames.java finds the base that holds it.
$funcs = @{}   # plain name -> list of { Addr, Cls, Sig, Body, Thunk }
foreach ($ch in $chunks) {
  if ($ch -notmatch '^(\S+) @ ([0-9a-f]{8})(.*)') { continue }
  $nm = $Matches[1]; $ad = $Matches[2]; $th = $Matches[3] -match 'thunk'
  $i = $ch.IndexOf('{'); if ($i -lt 0) { continue }
  $head = $ch.Substring(0, $i)
  $sig = ($head -split "`n" | Where-Object { $_ -match "\b(\w+::)?$([regex]::Escape($nm))\(" } | Select-Object -Last 1)
  $fc = if ($sig -match "(\w+)::$([regex]::Escape($nm))\(") { $Matches[1] } else { '' }
  if (-not $funcs[$nm]) { $funcs[$nm] = [System.Collections.Generic.List[object]]::new() }
  $funcs[$nm].Add([pscustomobject]@{ Addr = $ad; Cls = $fc; Sig = "$sig"; Body = $ch.Substring($i); Thunk = $th })
}
function Resolve-Helper([string]$name, [string]$cls, [int]$depth = 0) {
  $c = @($funcs[$name]); if (-not $c.Count -or $depth -gt 3) { return $null }
  # an ILT thunk carries its target's name: keep the body
  if ($c.Count -gt 1) { $nt = @($c | Where-Object { -not $_.Thunk }); if ($nt.Count) { $c = $nt } }
  if ($c.Count -gt 1) { $c = @($c | Where-Object { $_.Cls -eq $cls }); if ($c.Count -ne 1) { return $null } }
  $f = $c[0]
  # a forwarder (ILT thunk, or a body that only calls one function with the same arguments)
  if ($f.Body -match '^\{\s*(?:return )?(\w+)\((?:\(\w+ \*?\))?(this|param_1)(,[^;]*)?\);\s*(return;\s*)?\}\s*$') {
    $r = Resolve-Helper $Matches[1] $cls ($depth + 1); if ($r) { return $r }
  }
  return $f
}
# the offset an expression reaches from the start of the object: typed (this->a.b.field_0xN, bases at
# offset 0) or raw (*(T *)(this + N), *(T *)((int)this + N))
function Get-FieldOffset([string]$expr, [string]$thisVar) {
  $t = [regex]::Escape($thisVar)
  if ($expr -match "^\(?$t->(?:super_\w+\)?\.)*field_0x([0-9a-f]+)$") { return $Matches[1] }
  if ($expr -match "^\*\([\w ]+\*\)\(\(?(?:\(\w+\))?$t\)? \+ (0x[0-9a-f]+|\d+)\)$") { return '{0:x}' -f [Convert]::ToInt32($Matches[1], $(if ($Matches[1] -like '0x*') { 16 } else { 10 })) }
  return $null
}
$p2 = 0
foreach ($ch in $chunks) {
  if ($ch -notmatch '^(\S+) @ ([0-9a-f]{8})(.*)') { continue }
  $addr = $Matches[2]; if ($Matches[3] -match 'thunk') { continue }
  if ($ch -notmatch '(\w+)::(get|set)_(\w+)\((\w+) \*this') { continue }
  $cls = $Matches[1]; $kind = $Matches[2]; $prop = $Matches[3]
  $body = $ch.Substring($ch.IndexOf('{')) -replace '\s+', ' '
  $hname = $null
  if ($kind -eq 'set' -and $body -match '(\w+) = \w+\(this,param_1\); (\w+)\((?:\(\w+ \*?\))?this,(?:\(\w+\))?\1\); return; \}') { $hname = $Matches[2] }
  if ($kind -eq 'get' -and $body -match '(\w+) = (?:\(\w+\))?(\w+)\((?:\(\w+ \*?\))?this\); \w+\(param_1,&DAT_\w+,(?:\(\w+\))?(?:CONCAT31\(\w+,)?\1\)?\); return; \}') { $hname = $Matches[2] }
  if (-not $hname) { continue }
  $h = Resolve-Helper $hname $cls
  if (-not $h) { $skipped.Add("$addr $cls::${kind}_$prop helper $hname not found or ambiguous"); continue }
  # the helper's this and value parameters
  $thisVar = if ($h.Sig -match '\*this[,)]') { 'this' } else { 'param_1' }
  $valVar = if ($thisVar -eq 'this') { 'param_1' } else { 'param_2' }
  $hb = $h.Body -replace '\s+', ' '
  $off = $null
  if ($kind -eq 'set') {
    $hits = @([regex]::Matches($hb, "([^;{}]+?) = (?:\([\w ]+\))?$valVar;") | ForEach-Object { Get-FieldOffset $_.Groups[1].Value.Trim() $thisVar } | Where-Object { $_ } | Select-Object -Unique)
    if ($hits.Count -eq 1) { $off = $hits[0] }
  } else {
    if ($hb -match '^\{ (?:return ([^;]+);) \}$') { $off = Get-FieldOffset $Matches[1].Trim() $thisVar }
  }
  if (-not $off) { $skipped.Add("$addr $cls::${kind}_$prop helper $($h.Addr) does not just $(if ($kind -eq 'set') { 'store' } else { 'return' }) one field"); continue }
  $k = "$cls|$off"
  if (-not $votes[$k]) { $votes[$k] = [System.Collections.Generic.List[object]]::new() }
  $votes[$k].Add([pscustomobject]@{ Name = $prop; Kind = $kind; Func = "$cls::${kind}_$prop @ $addr via helper @ $($h.Addr)" })
  $p2++
}
Write-Host "pass 2 (through helpers): $p2 handler(s)"
$rows = [System.Collections.Generic.List[object]]::new()
$nameTaken = @{}
# rows of an earlier plan stay: once applied, their fields no longer show as field_0x in the C
$seen = @{}
if (Test-Path $Out) {
  foreach ($r in (Import-Csv $Out -Delimiter "`t")) {
    $rows.Add($r); $seen["$($r.struct)|$($r.offset -replace '^0x','')"] = 1; $nameTaken["$($r.struct)|$($r.name)"] = $r.offset -replace '^0x', ''
  }
}
$kept = $rows.Count
foreach ($k in ($votes.Keys | Sort-Object)) {
  if ($seen[$k]) { continue }
  $st, $off = $k -split '\|'
  $names = @($votes[$k] | Select-Object -ExpandProperty Name -Unique)
  if ($names.Count -ne 1) { $skipped.Add("$st +0x$off claimed by " + ($names -join ', ')); continue }
  $n = $names[0]
  if ($nameTaken["$st|$n"]) { $skipped.Add("$st.$n already names +0x$($nameTaken["$st|$n"]); +0x$off left"); continue }
  $nameTaken["$st|$n"] = $off
  $how = ($votes[$k] | ForEach-Object { if ($_.Kind -eq 'get') { "read by $($_.Func)" } else { "stored by $($_.Func)" } }) -join '; '
  $rows.Add([pscustomobject]@{ struct = $st; offset = "0x$off"; name = $n; evidence = $how })
}
$rows | Export-Csv $Out -Delimiter "`t" -NoTypeInformation -Encoding UTF8
(Get-Content $Out) -replace '"', '' | Set-Content $Out -Encoding UTF8
$skipped | Set-Content ($Out -replace '\.plan\.tsv$', '.skipped.txt') -Encoding UTF8
[pscustomobject]@{ Fields = $rows.Count; FromEarlierPlan = $kept; New = $rows.Count - $kept; Structs = @($rows | Select-Object -ExpandProperty struct -Unique).Count; Skipped = $skipped.Count }
