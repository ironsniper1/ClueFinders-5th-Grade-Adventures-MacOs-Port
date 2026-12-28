# Carries 4th Grade names to 5th Grade through the vtables of classes that have the same name in both games.
# Both compilers lay out virtual functions in declaration order, so a class's tables should line up, apart from
# slots added or removed between the two versions. For each class, the two slot-name sequences are aligned on
# slots whose names agree (normalized: lower case, letters only, without a Class:: or area_ prefix, play_/get_/
# set_ kept as part of the word), by longest common subsequence. In a gap of the same length (at most 3) on both
# sides, a 5th Grade slot whose function has an automatic name is paired with the 4th Grade slot at the same
# position if that function has a real name. A class needs at least 3 agreeing slots and agreement on 60% of the
# slots that are named in both games. Every pair still needs a look at the 5th Grade code before it is applied.
# Inputs (read only): cf4 4THADV32.EXE (vtable bytes), cf4 notes\classes.txt (vtable addresses),
# cf4 notes\coverage\4THADV32.EXE.c (names), notes\ref_cf4\cf5_vtables.txt (scripts\DumpVtables.java).
# Output: notes\ref_cf4\vtable_matches.tsv and a per-class summary on the screen.
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Cf4 = "$env:CF4_DECOMP")
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$auto4 = '^(FUN_|thunk_|LAB_|Unwind|caseD|switchD|vf[0-9A-Fa-f]+$)'

# --- cf4 names by address
$names4 = @{}
foreach ($m in [regex]::Matches([IO.File]::ReadAllText("$Cf4\notes\coverage\4THADV32.EXE.c"), '(?m)^// ---- (\S+) @ ([0-9a-f]{8})')) { $names4[[Convert]::ToInt64($m.Groups[2].Value, 16)] = $m.Groups[1].Value }

# --- cf4 PE sections
$pe = [IO.File]::ReadAllBytes("$Cf4\bin\4THADV32.EXE")
$e = [BitConverter]::ToInt32($pe, 0x3c); $nsec = [BitConverter]::ToUInt16($pe, $e + 6); $optsz = [BitConverter]::ToUInt16($pe, $e + 20)
$base = [BitConverter]::ToUInt32($pe, $e + 24 + 28); $sec0 = $e + 24 + $optsz
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $sec0 + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($pe, $o + 12); vs = [BitConverter]::ToUInt32($pe, $o + 8); raw = [BitConverter]::ToUInt32($pe, $o + 20); rs = [BitConverter]::ToUInt32($pe, $o + 16) } }
function Read-Va([long]$va) { $rva = $va - $base; foreach ($s in $secs) { if ($rva -ge $s.va -and $rva -lt $s.va + [Math]::Max($s.vs, $s.rs)) { $off = $s.raw + ($rva - $s.va); return [BitConverter]::ToUInt32($pe, [int]$off) } }; return $null }

$vt4 = @{}
foreach ($line in Get-Content "$Cf4\notes\classes.txt") {
  $f = $line -split "`t"; if ($f.Count -lt 4) { continue }
  $m = [regex]::Match($f[3], '^([0-9A-Fa-f]{8})\((\d+)\)'); if (-not $m.Success) { continue }
  $va = [Convert]::ToInt64($m.Groups[1].Value, 16); $n = [int]$m.Groups[2].Value
  $vt4[$f[0]] = @(for ($k = 0; $k -lt $n; $k++) { $p = Read-Va ($va + 4 * $k); $nm = $names4[[long]$p]; if (-not $nm) { $nm = '?' }; [pscustomobject]@{ addr = ('{0:x8}' -f $p); name = $nm } })
}

$vt5 = @{}
foreach ($line in Get-Content "$Root\notes\ref_cf4\cf5_vtables.txt") {
  $f = $line -split ' '; if (-not $vt5[$f[1]]) { $vt5[$f[1]] = [System.Collections.Generic.List[object]]::new() }
  $full = $f[4]; $short = $full -replace '^.*::', ''
  $vt5[$f[1]].Add([pscustomobject]@{ addr = $f[3]; name = $short; full = $full })
}

function Norm([string]$n) { $n = $n -replace '^.*::', '' -replace '^[a-z]+_(?=[A-Z])', ''; return ($n.ToLower() -replace '[^a-z]', '') }
function Is-Real5($n) { return $n -notmatch $auto -and $n -ne '_purecall' }
function Is-Real4($n) { return $n -ne '?' -and $n -notmatch $auto4 -and $n -ne '_purecall' -and $n -notmatch '^pure_' }

$same = @{}; $all = @{}
$out = [System.Collections.Generic.List[string]]::new()
$out.Add("cf5_addr`tcf5_name`tcf4_addr`tcf4_name`tclass`tslot`tevidence")
foreach ($c in ($vt5.Keys | Sort-Object)) {
  if (-not $vt4.ContainsKey($c)) { continue }
  $A = $vt5[$c]; $B = $vt4[$c]; $n = $A.Count; $m = $B.Count
  $na = @($A | % { if (Is-Real5 $_.name) { Norm $_.name } else { '' } }); $nb = @($B | % { if (Is-Real4 $_.name) { Norm $_.name } else { '' } })
  # LCS on agreeing names
  $L = New-Object 'int[,]' ($n + 1), ($m + 1)
  for ($i = $n - 1; $i -ge 0; $i--) { for ($j = $m - 1; $j -ge 0; $j--) {
    $x = $na[$i]; $y = $nb[$j]
    if ($x -and $x -eq $y) { $L[$i, $j] = $L[($i + 1), ($j + 1)] + 1 } else { $p = $L[($i + 1), $j]; $q = $L[$i, ($j + 1)]; $L[$i, $j] = [Math]::Max($p, $q) } } }
  $pairs = @(); $i = 0; $j = 0
  while ($i -lt $n -and $j -lt $m) { $x = $na[$i]; $y = $nb[$j]; if ($x -and $x -eq $y) { $pairs += , @($i, $j); $i++; $j++ } elseif ($L[($i + 1), $j] -ge $L[$i, ($j + 1)]) { $i++ } else { $j++ } }
  # agreement: same-index slots named in both
  $both = 0; $agree = 0
  for ($k = 0; $k -lt [Math]::Min($n, $m); $k++) { if ($na[$k] -and $nb[$k]) { $both++; if ($na[$k] -eq $nb[$k]) { $agree++ } } }
  $ok = $pairs.Count -ge 3 -and $both -gt 0 -and ($agree / $both) -ge 0.6
  $props = 0
  if ($ok) {
    $anchors = @(, @(-1, -1)) + $pairs + @(, @($n, $m))
    for ($t = 0; $t -lt $anchors.Count - 1; $t++) {
      $a0 = $anchors[$t][0]; $b0 = $anchors[$t][1]; $a1 = $anchors[$t + 1][0]; $b1 = $anchors[$t + 1][1]
      $ga = $a1 - $a0 - 1; $gb = $b1 - $b0 - 1
      if ($ga -ne $gb -or $ga -lt 1 -or $ga -gt 3) { continue }
      for ($k = 1; $k -le $ga; $k++) {
        $s5 = $A[$a0 + $k]; $s4 = $B[$b0 + $k]
        if ((Is-Real5 $s5.name) -or -not (Is-Real4 $s4.name)) { continue }
        $out.Add("$($s5.addr)`t$($s5.full)`t$($s4.addr)`t$($s4.name)`t$c`t$($a0 + $k)`tslot $($a0 + $k) of $c; cf5 table $n slots, cf4 $m; $($pairs.Count) slots agree by name (same index: $agree of $both); gap of $ga between agreeing slots $a0 and $a1")
        $props++
      }
    }
  }
  if ($n -eq $m) {
    # equal-length tables: same index, collected per 5th Grade function (a base function sits in many tables)
    for ($k = 0; $k -lt $n; $k++) {
      $s5 = $A[$k]; $s4 = $B[$k]
      if ($s5.name -ne '_purecall' -and $s4.name -ne '?' -and $s4.name -ne '_purecall') {
        if (-not $all[$s5.addr]) { $all[$s5.addr] = @{} }; $all[$s5.addr][$s4.addr] = "$c[$k]"
      }
      if ((Is-Real5 $s5.name) -or -not (Is-Real4 $s4.name)) { continue }
      if (-not $same[$s5.addr]) { $same[$s5.addr] = [System.Collections.Generic.List[object]]::new() }
      $same[$s5.addr].Add([pscustomobject]@{ full = $s5.full; n4 = $s4.name; a4 = $s4.addr; c = $c; k = $k })
    }
  }
  "{0,-28} cf5 {1,3} cf4 {2,3}  lcs {3,3}  same-index {4,3}/{5,-3} {6} proposals {7}" -f $c, $n, $m, $pairs.Count, $agree, $both, $(if ($ok) { 'OK ' } else { '-- ' }), $props
}
[IO.File]::WriteAllLines("$Root\notes\ref_cf4\vtable_matches.tsv", [string[]]$out, (New-Object Text.UTF8Encoding $false))
# same-index pairs: kept when every table holding the 5th Grade function names the same 4th Grade function
$so = [System.Collections.Generic.List[string]]::new()
$so.Add("cf5_addr`tcf5_name`tcf4_addr`tcf4_name`ttables`tevidence")
foreach ($a in ($same.Keys | Sort-Object)) {
  $g = $same[$a]; $n4s = @($g | % { $_.a4 } | Select-Object -Unique)
  if ($n4s.Count -ne 1) { continue }
  $where = ($g | % { "$($_.c)[$($_.k)]" }) -join ','
  $so.Add("$a`t$($g[0].full)`t$($g[0].a4)`t$($g[0].n4)`t$($g.Count)`tsame slot of equal-length tables in both games: $where")
}
[IO.File]::WriteAllLines("$Root\notes\ref_cf4\vtable_same_index.tsv", [string[]]$so, (New-Object Text.UTF8Encoding $false))
"same-index: $($so.Count - 1) -> notes\ref_cf4\vtable_same_index.tsv"
# every consistent same-index function pair (anchors for Match-Cf4Calls.ps1): one partner on each side
$back = @{}; foreach ($a in $all.Keys) { foreach ($b in $all[$a].Keys) { if (-not $back[$b]) { $back[$b] = @{} }; $back[$b][$a] = 1 } }
$ao = [System.Collections.Generic.List[string]]::new(); $ao.Add("cf5`tcf4`twhere")
foreach ($a in ($all.Keys | Sort-Object)) { $bs = @($all[$a].Keys); if ($bs.Count -ne 1) { continue }; if ($back[$bs[0]].Count -ne 1) { continue }; $ao.Add("$a`t$($bs[0])`t$($all[$a][$bs[0]])") }
[IO.File]::WriteAllLines("$Root\notes\ref_cf4\vtable_pairs_all.tsv", [string[]]$ao, (New-Object Text.UTF8Encoding $false))
"all pairs: $($ao.Count - 1) -> notes\ref_cf4\vtable_pairs_all.tsv"
"proposals: $($out.Count - 1) -> notes\ref_cf4\vtable_matches.tsv"
