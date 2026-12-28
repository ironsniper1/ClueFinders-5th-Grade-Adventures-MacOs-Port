# Puts untyped methods (void *this, in no class) into the class whose vtable holds them. The slots are read
# from the exe (vtable address and slot count from notes\classes\classes.tsv; ILT thunks followed). A function
# found in exactly one class's vtable is that class's own override, so `this` is that class. A function in
# several vtables (inherited, or identical code shared) is left alone. Only named classes are used.
# Output: notes\classes\vtable_methods.plan.tsv (address, name, class, votes, round, evidence) for ApplyMethodClasses.java
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$src = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
$exe = Get-ChildItem -Path (Split-Path $Root -Parent) -Recurse -Filter 5THAD32.EXE | Where-Object { $_.FullName -notmatch '\\(decomp)\\' } | Select-Object -First 1
$img = [IO.File]::ReadAllBytes($exe.FullName)
$pe = [BitConverter]::ToInt32($img, 0x3c); $nsec = [BitConverter]::ToUInt16($img, $pe + 6); $opt = [BitConverter]::ToUInt16($img, $pe + 20); $ib = [BitConverter]::ToUInt32($img, $pe + 52)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $pe + 24 + $opt + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($img, $o + 12); vs = [BitConverter]::ToUInt32($img, $o + 8); raw = [BitConverter]::ToUInt32($img, $o + 20) } }
function Read-Dword([uint32]$va) { $rva = $va - $ib; foreach ($sc in $secs) { if ($rva -ge $sc.va -and $rva -lt $sc.va + $sc.vs) { return [BitConverter]::ToUInt32($img, [int]($rva - $sc.va + $sc.raw)) } }; $null }
$thunk = @{}; foreach ($t in [regex]::Matches($src, '(?m)^// ---- \S+ @ ([0-9a-f]{8})  \(thunk\)\r?\n\r?\n/\* thunk: jumps to \S+ @ ([0-9a-f]{8})')) { $thunk[$t.Groups[1].Value] = $t.Groups[2].Value }
# which classes' vtables hold each function
$holders = @{}
foreach ($c in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") {
  $cn = if ($ren[$c.name]) { $ren[$c.name] } else { $c.name }
  for ($s = 0; $s -lt [int]$c.slots; $s++) {
    $p = Read-Dword ([Convert]::ToUInt32($c.vtable, 16) + 4 * $s); if ($null -eq $p) { break }
    $a = '{0:x8}' -f $p; if ($thunk[$a]) { $a = $thunk[$a] }
    if (-not $holders[$a]) { $holders[$a] = [ordered]@{} }
    $holders[$a]["$cn"] = "$($c.vtable)[$s]"
  }
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`tname`tclass`tvotes`tround`tevidence")
$shared = 0; $unnamed = 0
foreach ($m in [regex]::Matches($src, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(?!  \(thunk\))\r?\n(.*?)(?=^// ---- )')) {
  $at = $m.Groups[2].Value
  if (-not $holders[$at]) { continue }
  $nocm = [regex]::Replace($m.Groups[3].Value, '(?s)/\*.*?\*/', '')
  if ($nocm -notmatch '(?m)^[^\n{]*?\b(?<!::)(\w+)\(void \*this') { continue }
  $h = $holders[$at]
  if ($h.Count -ne 1) { $shared++; continue }
  $cls = @($h.Keys)[0]
  if ($cls -like 'Class_*') { $unnamed++; continue }
  $out.Add("$at`t$($Matches[1])`t$cls`t1`t1`tthe only vtable that holds it is $cls's (slot $(@($h.Values)[0]))")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\vtable_methods.plan.tsv'), $out)
"planned: $($out.Count - 1); in several vtables: $shared; only in an unnamed class's vtable: $unnamed"
