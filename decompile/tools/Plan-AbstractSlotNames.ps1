# Names abstract vtable slots. A slot that holds _purecall (the MSVC stub that calls _amsg_exit(25)) has no
# function of its own; its name is the one every override in the subclasses gives it. Planned only when all
# subclasses that fill the slot with a named function agree on the name (overload suffixes _2.. ignored).
# Output: notes\engine_match\abstract_slots.plan.tsv (vtbl, slot, name, evidence) for ApplyVtableSlotNames.java.
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$PureCall = '004a2b6a')
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|_purecall)'

$img = [IO.File]::ReadAllBytes("$Root\..\HD\Win\5THAD32.EXE")
$pe = [BitConverter]::ToInt32($img, 0x3c); $nsec = [BitConverter]::ToUInt16($img, $pe + 6); $opt = [BitConverter]::ToUInt16($img, $pe + 20); $ib = [BitConverter]::ToUInt32($img, $pe + 52)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $pe + 24 + $opt + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($img, $o + 12); vs = [BitConverter]::ToUInt32($img, $o + 8); raw = [BitConverter]::ToUInt32($img, $o + 20) } }
function Read-Dword([uint32]$va) { $rva = $va - $ib; foreach ($sc in $secs) { if ($rva -ge $sc.va -and $rva -lt $sc.va + $sc.vs) { return [BitConverter]::ToUInt32($img, [int]($rva - $sc.va + $sc.raw)) } }; $null }

$src = [IO.File]::ReadAllText("$Root\output\5THAD32.EXE\5THAD32.EXE.c")
$thunk = @{}
foreach ($t in [regex]::Matches($src, '(?m)^// ---- \S+ @ ([0-9a-f]{8})  \(thunk\)\r?\n\r?\n/\* thunk: jumps to \S+ @ ([0-9a-f]{8})')) { $thunk[$t.Groups[1].Value] = $t.Groups[2].Value }
$fname = @{}; foreach ($h in [regex]::Matches($src, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})\r?$')) { $fname[$h.Groups[2].Value] = $h.Groups[1].Value }
function Resolve([string]$a) { while ($thunk[$a]) { $a = $thunk[$a] }; $a }

$rename = @{}
foreach ($l in Get-Content "$Root\notes\engine_match\classes.plan.tsv" | Select-Object -Skip 1) { $p = $l -split "`t"; if ($p.Count -ge 2 -and $p[0]) { $rename[$p[0]] = $p[1] } }
function Current([string]$n) { $seen = 0; while ($rename[$n] -and $seen -lt 10) { $n = $rename[$n]; $seen++ }; $n }
$cls = @{}
foreach ($l in Get-Content "$Root\notes\classes\classes.tsv" | Select-Object -Skip 1) {
  $p = $l -split "`t"; $c = Current $p[1]
  if (-not $cls[$c]) { $cls[$c] = [pscustomobject]@{ vt = $p[0]; base = $(if ($p[4]) { Current $p[4] } else { '' }); slots = [int]$p[5] } }
}
function Test-Base([string]$b, [string]$c) { $x = $cls[$c].base; $n = 0; while ($x -and $n -lt 30) { if ($x -eq $b) { return $true }; $x = $cls[$x].base; $n++ }; $false }
function Slot([string]$c, [int]$s) { $v = Read-Dword ([Convert]::ToUInt32($cls[$c].vt, 16) + 4 * $s); if ($null -eq $v) { return $null }; Resolve ('{0:x8}' -f $v) }

$rows = New-Object System.Collections.ArrayList; $disagree = 0; $none = 0
foreach ($c in ($cls.Keys | Sort-Object)) {
  for ($s = 0; $s -lt $cls[$c].slots; $s++) {
    if ((Slot $c $s) -ne $PureCall) { continue }
    $names = @{}
    foreach ($d in $cls.Keys) {
      if (-not (Test-Base $c $d) -or $s -ge $cls[$d].slots) { continue }
      $a = Slot $d $s; if (-not $a -or $a -eq $PureCall -or -not $fname[$a]) { continue }
      $n = $fname[$a]; if ($n -match $auto -or $n -match '^~') { continue }   # a destructor name is never an override name
      $n = $n -replace '_\d+$', ''
      if (-not $names[$n]) { $names[$n] = New-Object System.Collections.ArrayList }
      [void]$names[$n].Add("$d @ $a")
    }
    if ($names.Count -eq 0) { $none++; continue }
    if ($names.Count -gt 1) { $disagree++; continue }
    $n = @($names.Keys)[0]
    [void]$rows.Add("${c}_vtbl`t$s`t$n`tabstract slot (_purecall); every named override agrees: " + (($names[$n] | Select-Object -First 4) -join ', ') + $(if ($names[$n].Count -gt 4) { " (+$($names[$n].Count - 4) more)" } else { '' }))
  }
}
[IO.File]::WriteAllLines("$Root\notes\engine_match\abstract_slots.plan.tsv", [string[]](@("vtbl`tslot`tname`tevidence") + $rows), (New-Object Text.UTF8Encoding $false))
"planned: $($rows.Count) abstract slots; overrides disagree: $disagree; no named override: $none"
