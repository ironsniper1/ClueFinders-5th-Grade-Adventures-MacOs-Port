# Carries 4th Grade function names to 5th Grade through the call graph. Anchors: functions whose short name is
# the same in both games and unique in each (script handlers, class methods named from evidence in both
# projects), plus notes\ref_cf4\string_matches.tsv. For an anchored pair, the two lists of called functions
# (in the order the decompiler prints them, repeats of the same callee dropped; thunks followed) are aligned on
# the callees already paired (longest common subsequence, at least one). In a gap of the same length (at most 3)
# on both sides, a 5th Grade callee with an automatic name is paired with the 4th Grade callee at the same
# position if that one has a real name. Every pair still needs a look at the 5th Grade code before it is applied. A callee given two different partners is dropped. Repeated until
# nothing changes; each new pair is a new anchor.
# Input: output\5THAD32.EXE\5THAD32.EXE.c and cf4\decomp\notes\coverage\4THADV32.EXE.c (read only)
# Output: notes\ref_cf4\call_matches.tsv (cf5 addr, cf5 name, cf4 addr, cf4 name, round, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Cf4 = "$env:CF4_DECOMP\notes\coverage\4THADV32.EXE.c", [switch]$VtableShort)
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_|LAB_|caseD|switchD)'
$auto4 = '^(FUN_|thunk_|LAB_|Unwind|caseD|switchD)'
$lib = '^(operator_new|operator_delete|_purecall|memset|memcpy|strlen|strcpy|strcmp|sprintf|free|malloc|_?str\w*|rtl_\w*|__\w*)$'
function Load([string]$path) {
  $c = [IO.File]::ReadAllText($path)
  $secs = [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')
  $byName = @{}; $fs = @{}
  # thunks (MSVC incremental-link stubs) carry their target's name: index the real functions only
  foreach ($s in $secs) { if ($s.Groups[3].Value) { continue }; $n = $s.Groups[1].Value; if (-not $byName[$n]) { $byName[$n] = @() }; $byName[$n] += $s.Groups[2].Value }
  foreach ($s in $secs) {
    $a = $s.Groups[2].Value; $thunk = [bool]$s.Groups[3].Value
    $b = $s.Groups[4].Value -replace '(?s)/\*.*?\*/', ''
    $i = $b.IndexOf('{'); if ($i -lt 0) { continue }; $b = $b.Substring($i)
    $calls = [System.Collections.Generic.List[string]]::new()
    foreach ($m in [regex]::Matches($b, '(?<![\w>.])(?:(\w+)::)?(~?\w+)\s*\(')) {
      $n = $m.Groups[2].Value
      if ($n -in 'if', 'while', 'for', 'switch', 'return', 'sizeof', 'CONCAT31', 'CONCAT22', 'CONCAT13', 'SUB41', 'ZEXT14', 'SEXT14') { continue }
      $t = $byName[$n]; if (-not $t -or $t.Count -ne 1) { continue }
      if ($calls.Count -and $calls[$calls.Count - 1] -eq $t[0]) { continue }
      $calls.Add($t[0])
    }
    $fs[$a] = [pscustomobject]@{ addr = $a; name = $s.Groups[1].Value; thunk = $thunk; calls = $calls }
  }
  # a thunk stands for its target
  foreach ($f in $fs.Values) { if ($f.thunk -and $f.calls.Count -eq 1) { $f | Add-Member target $f.calls[0] } }
  [pscustomobject]@{ fs = $fs; byName = $byName }
}
$G5 = Load (Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c')
$G4 = Load $Cf4
function Res($G, $a) { $k = 0; while ($G.fs[$a] -and $G.fs[$a].target -and $k -lt 4) { $a = $G.fs[$a].target; $k++ }; $a }
$p54 = @{}; $p45 = @{}; $why = @{}; $rnd = @{}
function Pair($a5, $a4, $r, $e) { if ($p54.ContainsKey($a5) -or $p45.ContainsKey($a4)) { return $false }; $p54[$a5] = $a4; $p45[$a4] = $a5; $why[$a5] = $e; $rnd[$a5] = $r; $true }
# anchors: same short name, unique in both games, not automatic, not a library routine
$n4 = @{}; foreach ($f in $G4.fs.Values) { if ($f.thunk) { continue }; if ($n4.ContainsKey($f.name)) { $n4[$f.name] = $null } else { $n4[$f.name] = $f } }
$n5 = @{}; foreach ($f in $G5.fs.Values) { if ($f.thunk) { continue }; if ($n5.ContainsKey($f.name)) { $n5[$f.name] = $null } else { $n5[$f.name] = $f } }
$anch = 0
foreach ($k in $n5.Keys) { if ($k -match $auto -or $k -match $lib -or $k -match '^(entry|WinMain)$') { continue }; $a = $n5[$k]; $b = $n4[$k]; if ($a -and $b) { if (Pair $a.addr $b.addr 0 "same name in both games") { $anch++ } } }
$sm = Join-Path $Root 'notes\ref_cf4\string_matches.tsv'
if (Test-Path $sm) { foreach ($x in Import-Csv $sm -Delimiter "`t") { if (Pair $x.cf5 $x.cf4 0 "same unique strings") { $anch++ } } }
# same slot of equal-length vtables of the same class (tools\Match-Cf4Vtables.ps1)
$vp = Join-Path $Root 'notes\ref_cf4\vtable_pairs_all.tsv'
$vtAnchor = @{}
if (Test-Path $vp) { foreach ($x in Import-Csv $vp -Delimiter "`t") { if (Pair $x.cf5 $x.cf4 0 "same vtable slot ($($x.where))") { $anch++; $vtAnchor[$x.cf5] = 1 } } }
"anchors: $anch"
$new = @()
for ($r = 1; $r -le 15; $r++) {
  $cand = @{}; $bad = @{}
  foreach ($a5 in @($p54.Keys)) {
    $f5 = $G5.fs[$a5]; $f4 = $G4.fs[$p54[$a5]]; if (-not $f5 -or -not $f4) { continue }
    $A = @($f5.calls | ForEach-Object { Res $G5 $_ } | Where-Object { $G5.fs[$_].name -notmatch $lib })
    $B = @($f4.calls | ForEach-Object { Res $G4 $_ } | Where-Object { $G4.fs[$_].name -notmatch $lib })
    $la = $A.Count; $lb = $B.Count
    if ($la -eq 0 -or $lb -eq 0 -or $la * $lb -gt 40000) { continue }
    # longest common subsequence of already-paired callees: the anchors
    $L = New-Object 'int[,]' ($la + 1), ($lb + 1)
    for ($i = $la - 1; $i -ge 0; $i--) { for ($j = $lb - 1; $j -ge 0; $j--) {
      if ($p54[$A[$i]] -eq $B[$j]) { $L[$i, $j] = $L[($i + 1), ($j + 1)] + 1 } else { $dn = $L[($i + 1), $j]; $rt = $L[$i, ($j + 1)]; $L[$i, $j] = [Math]::Max($dn, $rt) } } }
    $an = @(); $i = 0; $j = 0
    while ($i -lt $la -and $j -lt $lb) { if ($p54[$A[$i]] -eq $B[$j]) { $an += ,@($i, $j); $i++; $j++ } elseif ($L[($i + 1), $j] -ge $L[$i, ($j + 1)]) { $i++ } else { $j++ } }
    $agree = $an.Count
    # at least one callee already paired: without one, 4 of 6 pairs checked by hand were wrong.
    # Exception (-VtableShort): a pair from the same vtable slot whose call lists have the same length, at most 3
    if ($agree -eq 0 -and -not ($VtableShort -and $vtAnchor[$a5] -and $la -eq $lb -and $la -le 3)) { continue }
    $an += ,@($la, $lb)
    $pi = 0; $pj = 0
    foreach ($q in $an) {
      $ga = $q[0] - $pi
      if ($ga -eq $q[1] - $pj -and $ga -le 3) {
        for ($k = 0; $k -lt $ga; $k++) {
          $x = $A[$pi + $k]; $y = $B[$pj + $k]
          if ($p54.ContainsKey($x) -or $p45.ContainsKey($y)) { continue }
          if ($G5.fs[$x].name -notmatch $auto -or $G4.fs[$y].name -match $auto4) { continue }
          $e = "callee $($pi + $k) of $($f5.name) ~ 4th Grade $($f4.name) ($la vs $lb calls, $agree already paired around it)"
          if ($cand.ContainsKey($x) -and $cand[$x][0] -ne $y) { $bad[$x] = 1 } else { $cand[$x] = @($y, $e) }
        }
      }
      $pi = $q[0] + 1; $pj = $q[1] + 1
    }
  }
  $rev = @{}; foreach ($x in $cand.Keys) { $y = $cand[$x][0]; if ($rev.ContainsKey($y) -and $rev[$y] -ne $x) { $bad[$x] = 1; $bad[$rev[$y]] = 1 } else { $rev[$y] = $x } }
  $n = 0; foreach ($x in $cand.Keys) { if ($bad[$x]) { continue }; if (Pair $x $cand[$x][0] $r $cand[$x][1]) { $n++; $new += $x } }
  "round $r`: $n new pairs ($($bad.Count) conflicting dropped)"
  if ($n -eq 0) { break }
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("cf5`tcf5Name`tcf4`tcf4Name`tround`tevidence")
foreach ($x in $new) { $out.Add("$x`t$($G5.fs[$x].name)`t$($p54[$x])`t$($G4.fs[$p54[$x]].name)`t$($rnd[$x])`t$($why[$x])") }
[IO.File]::WriteAllLines((Join-Path $Root 'notes\ref_cf4\call_matches.tsv'), $out, (New-Object Text.UTF8Encoding $false))
"new pairs: $($new.Count) -> notes\ref_cf4\call_matches.tsv"
