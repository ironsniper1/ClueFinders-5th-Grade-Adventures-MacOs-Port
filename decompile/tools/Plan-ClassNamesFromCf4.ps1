# Names the game's unnamed classes (Class_<vtable>) from 4th Grade's Borland RTTI (notes\ref_cf4\cf4_rtti_classes.txt,
# copied from cf4\decomp\notes\classes.txt: name, size, bases, vtables(slots)). RTTI names are the compiler's,
# so they are evidence; but they are another game, so a name is taken only where the class hierarchy agrees.
# The 53 classes both games already name have identical vtable slot counts, and the same base wherever both
# bases are named, so slot count and hierarchy are the test:
#   A (named subclass): U's named subclass C has, in 4th Grade, the direct base B; every named subclass of U
#     must give the same B; B is unused in 5th Grade; B's slot count equals U's; U's base agrees with B's base
#     (same name, or U's base is itself unnamed).
#   B (named base): U's base P is named; exactly one unused 4th Grade subclass of P has U's slot count (and, if
#     U has named subclasses, is their base).
# Repeated until nothing changes, since each new name is a new anchor.
# Output: notes\ref_cf4\class_names.plan.tsv (old, new, rule, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
function Tr($n) { if ($n -and $ren.ContainsKey($n)) { $ren[$n] } else { $n } }
$c5 = @{}
foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $n = Tr $x.name; $c5[$n] = [pscustomobject]@{ name = $n; base = (Tr $x.base); slots = [int]$x.slots; vt = $x.vtable } }
$c4 = @{}; $kids4 = @{}
foreach ($l in Get-Content (Join-Path $Root 'notes\ref_cf4\cf4_rtti_classes.txt') | Select-Object -Skip 4) {
  $p = $l -split "`t"; if ($p.Count -lt 3) { continue }
  $sl = if ($p[3] -match '\((\d+)\)') { [int]$Matches[1] } else { -1 }
  $bs = @($p[2] -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $c4[$p[0]] = [pscustomobject]@{ name = $p[0]; base = $(if ($bs.Count) { $bs[0] } else { '' }); bases = $bs; slots = $sl }
  if ($bs.Count) { if (-not $kids4[$bs[0]]) { $kids4[$bs[0]] = @() }; $kids4[$bs[0]] += $p[0] }
}
$name = @{}; foreach ($k in [string[]]@($c5.Keys)) { $name[$k] = $k }   # cf5 class -> current name
function Cur($n) { if ($n -and $name.ContainsKey($n)) { $name[$n] } else { $n } }
function Unnamed($n) { (Cur $n) -like 'Class_*' }
$plan = [ordered]@{}; $round = 0
do {
  $round++; $new = 0
  $used = @{}; foreach ($k in [string[]]@($c5.Keys)) { $used[(Cur $k)] = 1 }
  foreach ($u in [string[]]@([string[]]@($c5.Keys) | Where-Object { Unnamed $_ } | Sort-Object)) {
    $Ucls = $c5[$u]
    $kids = @($c5.Values | Where-Object { $_.base -eq $u -and -not (Unnamed $_.name) })
    $pick = $null; $rule = ''; $ev = ''
    # A: from named subclasses
    $bs = @($kids | ForEach-Object { $k4 = $c4[(Cur $_.name)]; if ($k4) { $k4.base } } | Select-Object -Unique)   # subclasses 4th Grade lacks do not vote
    if ($kids.Count -and $bs.Count -eq 1 -and $bs[0] -ne '?' -and $bs[0]) {
      $B = $bs[0]; $b4 = $c4[$B]
      $baseOk = (-not $Ucls.base) -or (Unnamed $Ucls.base) -or ((Cur $Ucls.base) -eq $b4.base) -or (-not $b4.base -and -not $Ucls.base)
      if ($b4 -and -not $used[$B] -and ($b4.slots -eq $Ucls.slots -or $b4.slots -lt 0 -or $Ucls.slots -eq 0) -and $baseOk) {
        $pick = $B; $rule = 'A'
        $ev = "4th Grade RTTI: $B is the direct base of " + (($kids | ForEach-Object { Cur $_.name }) -join ', ') + "; slots $($Ucls.slots)/$($b4.slots); base $(if ($Ucls.base) { Cur $Ucls.base } else { '-' })/$(if ($b4.base) { $b4.base } else { '-' })"
      }
    }
    # B: from a named base
    if (-not $pick -and $Ucls.base -and -not (Unnamed $Ucls.base)) {
      $P = Cur $Ucls.base
      $cands = @($kids4[$P] | Where-Object { -not $used[$_] -and $c4[$_].slots -eq $Ucls.slots })
      if ($kids.Count) { $cands = @($cands | Where-Object { $cn = $_; @($kids | Where-Object { $c4[(Cur $_.name)] -and $c4[(Cur $_.name)].base -eq $cn }).Count -eq $kids.Count }) }
      if ($cands.Count -eq 1) {
        $pick = $cands[0]; $rule = 'B'
        $ev = "4th Grade RTTI: the only unused subclass of $P with $($Ucls.slots) vtable slots ($(@($kids4[$P]).Count) subclasses of $P there)"
      }
    }
    if ($pick) { $name[$u] = $pick; $used[$pick] = 1; $plan[$u] = [pscustomobject]@{ old = $u; new = $pick; rule = $rule; round = $round; ev = $ev }; $new++ }
  }
  "round ${round}: $new named"
} while ($new -gt 0 -and $round -lt 20)
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("old`tnew`trule`tevidence")
foreach ($p in $plan.Values) { $out.Add("$($p.old)`t$($p.new)`t$($p.rule)`tround $($p.round): $($p.ev)") }
[IO.File]::WriteAllLines((Join-Path $Root 'notes\ref_cf4\class_names.plan.tsv'), $out)
"named: $($plan.Count) of $(@($c5.Keys | Where-Object { $_ -like 'Class_*' }).Count) unnamed classes"
