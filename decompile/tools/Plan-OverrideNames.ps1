# Plans names for virtual overrides: when class C's vtable slot s holds a function with an automatic name, and
# the nearest base class that has slot s holds a different function with a real name there, the function is
# that virtual's override in C and gets the same name (C++ overrides share the base function's name).
# A function held by several vtables is planned only when every holder's base names it the same way.
# Output: notes\classes\override_names.plan.tsv in method_names.fix.tsv format (for ApplyMethodFixes.java).
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_)'

$img = [IO.File]::ReadAllBytes("$Root\..\HD\Win\5THAD32.EXE")
$pe = [BitConverter]::ToInt32($img, 0x3c); $nsec = [BitConverter]::ToUInt16($img, $pe + 6); $opt = [BitConverter]::ToUInt16($img, $pe + 20); $ib = [BitConverter]::ToUInt32($img, $pe + 52)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $pe + 24 + $opt + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($img, $o + 12); vs = [BitConverter]::ToUInt32($img, $o + 8); raw = [BitConverter]::ToUInt32($img, $o + 20) } }
function Read-Dword([uint32]$va) { $rva = $va - $ib; foreach ($sc in $secs) { if ($rva -ge $sc.va -and $rva -lt $sc.va + $sc.vs) { return [BitConverter]::ToUInt32($img, [int]($rva - $sc.va + $sc.raw)) } }; $null }

# functions: address -> name, class; thunks -> target address
$src = [IO.File]::ReadAllText("$Root\output\5THAD32.EXE\5THAD32.EXE.c")
$thunk = @{}
foreach ($t in [regex]::Matches($src, '(?m)^// ---- \S+ @ ([0-9a-f]{8})  \(thunk\)\r?\n\r?\n/\* thunk: jumps to \S+ @ ([0-9a-f]{8})')) { $thunk[$t.Groups[1].Value] = $t.Groups[2].Value }
$fn = @{}
$heads = [regex]::Matches($src, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})\r?$')
foreach ($h in $heads) {
  $name = $h.Groups[1].Value; $addr = $h.Groups[2].Value
  $chunk = $src.Substring($h.Index, [Math]::Min(3000, $src.Length - $h.Index))
  $m = [regex]::Match($chunk, '(?m)^(?!/\*|\s*\*|   )[^\r\n]*?\b([A-Za-z_][\w<>,]*)::' + [regex]::Escape($name) + '\s*\(')
  $fn[$addr] = [pscustomobject]@{ name = $name; cls = $(if ($m.Success) { $m.Groups[1].Value } else { 'Global' }) }
}
function Resolve([string]$a) { while ($thunk[$a]) { $a = $thunk[$a] }; $a }

# classes: old id -> current name; vtable and base
$rename = @{}
foreach ($l in Get-Content "$Root\notes\engine_match\classes.plan.tsv" | Select-Object -Skip 1) { $p = $l -split "`t"; if ($p.Count -ge 2 -and $p[0]) { $rename[$p[0]] = $p[1] } }
function Current([string]$n) { $seen = 0; while ($rename[$n] -and $seen -lt 10) { $n = $rename[$n]; $seen++ }; $n }
$cls = @{}
foreach ($l in Get-Content "$Root\notes\classes\classes.tsv" | Select-Object -Skip 1) {
  $p = $l -split "`t"
  $cls[(Current $p[1])] = [pscustomobject]@{ vt = $p[0]; base = $(if ($p[4]) { Current $p[4] } else { '' }); slots = [int]$p[5] }
}
function Slot([string]$c, [int]$s) { $v = Read-Dword ([Convert]::ToUInt32($cls[$c].vt, 16) + 4 * $s); if ($null -eq $v) { return $null }; Resolve ('{0:x8}' -f $v) }

$plans = @{}   # address -> list of [name, class, base, slot]
foreach ($c in $cls.Keys) {
  $k = $cls[$c]
  for ($s = 0; $s -lt $k.slots; $s++) {
    $a = Slot $c $s; if (-not $a -or -not $fn[$a]) { continue }
    if ($fn[$a].name -notmatch $auto) { continue }
    $b = $k.base; $named = $null; $via = $null
    while ($b -and $cls[$b]) {
      if ($s -ge $cls[$b].slots) { break }
      $ba = Slot $b $s
      if ($ba -and $ba -ne $a -and $fn[$ba]) { if ($fn[$ba].name -notmatch $auto) { $named = $fn[$ba].name; $via = $b }; break }
      $b = $cls[$b].base
    }
    # _purecall is the abstract-slot stub, not a name (Plan-AbstractSlotNames.ps1 names those slots instead)
    if (-not $named -or $named -match '^~' -or $named -eq '_purecall' -or $named -eq ($via -replace '<.*', '')) { continue }
    $named = $named -replace '_\d+$', ''
    if (-not $plans[$a]) { $plans[$a] = New-Object System.Collections.ArrayList }
    [void]$plans[$a].Add([pscustomobject]@{ name = $named; cls = $c; via = $via; slot = $s })
  }
}

$used = @{}
foreach ($f in $fn.Values) { $used["$($f.cls)::$($f.name)"] = 1 }
$rows = New-Object System.Collections.ArrayList
$disagree = 0
foreach ($a in ($plans.Keys | Sort-Object)) {
  $ps = $plans[$a]
  $names = @($ps | ForEach-Object { $_.name } | Sort-Object -Unique)
  if ($names.Count -ne 1) { $disagree++; continue }
  $f = $fn[$a]
  $target = if ($f.cls -ne 'Global') { $f.cls } elseif (@($ps | ForEach-Object { $_.cls } | Sort-Object -Unique).Count -eq 1) { $ps[0].cls } else { $null }
  if (-not $target) { $disagree++; continue }
  $n = $names[0]; $i = 1; $nm = $n
  while ($used["${target}::$nm"]) { $i++; $nm = "${n}_$i" }
  $used["${target}::$nm"] = 1
  $ev = 'override: slot ' + $ps[0].slot + ' of ' + (($ps | ForEach-Object { $_.cls }) -join ', ') + ', where the base ' + $ps[0].via + ' has ' + $n
  [void]$rows.Add("$a`t$($f.cls)::$($f.name)`t$target`t$nm`t$ev")
}
$out = "$Root\notes\classes\override_names.plan.tsv"
[IO.File]::WriteAllLines($out, [string[]](@("address`texpect`tclass`tname`tevidence") + $rows), (New-Object Text.UTF8Encoding $false))
"planned: $($rows.Count) overrides; held by vtables whose bases disagree (or no single class): $disagree"
