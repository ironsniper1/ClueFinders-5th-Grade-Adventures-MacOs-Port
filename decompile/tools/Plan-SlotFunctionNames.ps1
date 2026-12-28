# Names functions from the DLL-aligned vtable slot names (notes\engine_match\vslots.plan.tsv, made by
# Plan-VtableSlotNames.ps1): if class C's vtable slot s was matched to the DLL's C::name, and the function the
# game's vtable holds there still has an automatic name, that function is C::name. Small functions such as
# OMTrinket::box (return this+0x48) are too common for the fingerprint matcher; the slot alignment places them.
# A function held by several planned slots is named only if all agree; it goes into its own class if it has one,
# else into the planned class that is a base of all the others.
# Output: notes\classes\slot_function_names.plan.tsv in method_names.fix.tsv format (for ApplyMethodFixes.java).
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_)'

$img = [IO.File]::ReadAllBytes("$Root\..\HD\Win\5THAD32.EXE")
$pe = [BitConverter]::ToInt32($img, 0x3c); $nsec = [BitConverter]::ToUInt16($img, $pe + 6); $opt = [BitConverter]::ToUInt16($img, $pe + 20); $ib = [BitConverter]::ToUInt32($img, $pe + 52)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $pe + 24 + $opt + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($img, $o + 12); vs = [BitConverter]::ToUInt32($img, $o + 8); raw = [BitConverter]::ToUInt32($img, $o + 20) } }
function Read-Dword([uint32]$va) { $rva = $va - $ib; foreach ($sc in $secs) { if ($rva -ge $sc.va -and $rva -lt $sc.va + $sc.vs) { return [BitConverter]::ToUInt32($img, [int]($rva - $sc.va + $sc.raw)) } }; $null }

$src = [IO.File]::ReadAllText("$Root\output\5THAD32.EXE\5THAD32.EXE.c")
$thunk = @{}
foreach ($t in [regex]::Matches($src, '(?m)^// ---- \S+ @ ([0-9a-f]{8})  \(thunk\)\r?\n\r?\n/\* thunk: jumps to \S+ @ ([0-9a-f]{8})')) { $thunk[$t.Groups[1].Value] = $t.Groups[2].Value }
$fn = @{}
foreach ($h in [regex]::Matches($src, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})\r?$')) {
  $name = $h.Groups[1].Value; $addr = $h.Groups[2].Value
  $chunk = $src.Substring($h.Index, [Math]::Min(3000, $src.Length - $h.Index))
  $m = [regex]::Match($chunk, '(?m)^(?!/\*|\s*\*|   )[^\r\n]*?\b([A-Za-z_][\w<>,]*)::' + [regex]::Escape($name) + '\s*\(')
  $fn[$addr] = [pscustomobject]@{ name = $name; cls = $(if ($m.Success) { $m.Groups[1].Value } else { 'Global' }) }
}
function Resolve([string]$a) { while ($thunk[$a]) { $a = $thunk[$a] }; $a }

$rename = @{}
foreach ($l in Get-Content "$Root\notes\engine_match\classes.plan.tsv" | Select-Object -Skip 1) { $p = $l -split "`t"; if ($p.Count -ge 2 -and $p[0]) { $rename[$p[0]] = $p[1] } }
function Current([string]$n) { $seen = 0; while ($rename[$n] -and $seen -lt 10) { $n = $rename[$n]; $seen++ }; $n }
$cls = @{}
foreach ($l in Get-Content "$Root\notes\classes\classes.tsv" | Select-Object -Skip 1) {
  $p = $l -split "`t"; $cls[(Current $p[1])] = [pscustomobject]@{ vt = $p[0]; base = $(if ($p[4]) { Current $p[4] } else { '' }) }
}
function Test-Base([string]$b, [string]$c) { $x = $c; $n = 0; while ($x -and $n -lt 30) { if ($x -eq $b) { return $true }; $x = $cls[$x].base; $n++ }; $false }

$plans = @{}
foreach ($l in Get-Content "$Root\notes\engine_match\vslots.plan.tsv" | Select-Object -Skip 1) {
  $p = $l -split "`t"; if ($p.Count -lt 4) { continue }
  $c = $p[0] -replace '_vtbl$', ''; $s = [int]$p[1]; $nm = $p[2]
  if (-not $cls[$c]) { continue }
  $v = Read-Dword ([Convert]::ToUInt32($cls[$c].vt, 16) + 4 * $s); if ($null -eq $v) { continue }
  $a = Resolve ('{0:x8}' -f $v)
  if (-not $fn[$a] -or $fn[$a].name -notmatch $auto) { continue }
  if (-not $plans[$a]) { $plans[$a] = New-Object System.Collections.ArrayList }
  [void]$plans[$a].Add([pscustomobject]@{ name = $nm; cls = $c; slot = $s; ev = $p[3] })
}

$used = @{}; foreach ($f in $fn.Values) { $used["$($f.cls)::$($f.name)"] = 1 }
$rows = New-Object System.Collections.ArrayList; $skip = 0
foreach ($a in ($plans.Keys | Sort-Object)) {
  $ps = $plans[$a]; $names = @($ps | ForEach-Object { $_.name } | Sort-Object -Unique)
  if ($names.Count -ne 1) { $skip++; continue }
  $f = $fn[$a]; $classes = @($ps | ForEach-Object { $_.cls } | Sort-Object -Unique)
  $target = $null
  if ($f.cls -ne 'Global') { $target = $f.cls }
  else { foreach ($c in $classes) { if (@($classes | Where-Object { -not (Test-Base $c $_) }).Count -eq 0) { $target = $c } } }
  if (-not $target) { $skip++; continue }
  $n = $names[0]; $i = 1; $nm = $n
  while ($used["${target}::$nm"]) { $i++; $nm = "${n}_$i" }
  $used["${target}::$nm"] = 1
  $ev = 'DLL vtable slot alignment: ' + ($ps | Select-Object -First 1).ev + $(if ($classes.Count -gt 1) { " (also slot of $($classes.Count - 1) more classes)" } else { '' })
  [void]$rows.Add("$a`t$($f.cls)::$($f.name)`t$target`t$nm`t$ev")
}
[IO.File]::WriteAllLines("$Root\notes\classes\slot_function_names.plan.tsv", [string[]](@("address`texpect`tclass`tname`tevidence") + $rows), (New-Object Text.UTF8Encoding $false))
"planned: $($rows.Count); disagreeing or no common base: $skip"
