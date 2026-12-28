# Matches 5THAD32.EXE's functions to the launcher's engine DLLs (TLCLLTrinketcore.dll, TLCLLShelldll.dll,
# ompp32x.tlc), which are built from the same engine sources and export their real C++ names.
# Input: notes\engine_match\<binary>.fp.tsv from scripts\FuncFingerprints.java (game.fp.tsv for the game).
# Tiers, each counted only when a game function and a DLL function are the only ones left with the key:
#   exact   - same normalized instructions (addresses and constants >= 0x10000 masked), >= 6 instructions
#   strings - same list of referenced strings (>= 1), size within 30%
#   shape   - same mnemonic sequence, >= 12 instructions
#   calls   - a matched pair's callees, position by position, when both lists are the same length:
#             internal callees of similar size, and imported ones (X:Class::name) by the DLL export's name
#   callers - an unmatched function whose only callers are matched, called from the same position
# Repeated until nothing changes. Output: notes\engine_match\matches.tsv
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [switch]$Evaluate, [int]$MinScore = 350, [int]$Margin = 40)
$ErrorActionPreference = 'Stop'
$dir = Join-Path $Root 'notes\engine_match'
$bins = 'TLCLLTrinketcore.dll', 'TLCLLShelldll.dll', 'ompp32x.tlc'
function Load($path, $bin) {
  $list = [System.Collections.Generic.List[object]]::new()
  foreach ($r in Import-Csv $path -Delimiter "`t") {
    $list.Add([pscustomobject]@{ key = "$bin|$($r.addr)"; bin = $bin; addr = $r.addr; name = $r.name; n = [int]$r.ninstr; size = [int]$r.size
      full = $r.full; shape = $r.shape; callees = @(if ($r.callees) { $r.callees -split ';' }); strings = $r.strings; plate = $r.plate; tok = $r.tokens; idx = -1 })
  }
  $list
}
$GameF = Load (Join-Path $dir 'game.fp.tsv') 'game'
$RefF = [System.Collections.Generic.List[object]]::new()
foreach ($b in $bins) { foreach ($x in (Load (Join-Path $dir "$b.fp.tsv") $b)) { $RefF.Add($x) } }
$gBy = @{}; foreach ($x in $GameF) { $gBy[$x.addr] = $x }
$rBy = @{}; foreach ($x in $RefF) { $rBy[$x.key] = $x }
# exported name -> DLL function (only names that are unique across the three DLLs)
$rByName = @{}; $dupName = @{}
foreach ($x in $RefF) { if ($x.name -match '^(FUN_|thunk_|Unwind|LAB_|caseD|switchD)') { continue }; if ($rByName.ContainsKey($x.name)) { $dupName[$x.name] = 1 } else { $rByName[$x.name] = $x } }
foreach ($k in $dupName.Keys) { $rByName.Remove($k) }

# the game's class chains (classes.tsv, with the engine renames), for the fuzzy class check
$ecMap = @{}; $ecp = Join-Path $dir 'classes.plan.tsv'; if (Test-Path $ecp) { foreach ($x in Import-Csv $ecp -Delimiter "`t") { $ecMap[$x.old] = $x.new } }
$gBase = @{}; foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $n = if ($ecMap[$x.name]) { $ecMap[$x.name] } else { $x.name }; $b = if ($ecMap[$x.base]) { $ecMap[$x.base] } else { $x.base }; $gBase[$n] = $b }
function Game-Chain($n) { $c = @(); $k = 0; while ($gBase[$n] -and $k -lt 20) { $n = $gBase[$n]; $c += $n; $k++ }; $c }
$classAlias = @{ 'RBinkMovie' = 'RSmackerMovie' }   # the launcher's Bink movie class is the game's Smacker one
$g2r = @{}; $r2g = @{}; $tier = @{}; $why = @{}; $rejected = 0; $rejectedClass = 0
# functions whose name the game contradicts (notes\classes\method_names.fix.tsv) are never paired by fuzzy
$fixedAddr = @{}; $fxp = Join-Path $Root 'notes\classes\method_names.fix.tsv'; if (Test-Path $fxp) { foreach ($x in Import-Csv $fxp -Delimiter "`t") { $fixedAddr[$x.address] = 1 } }
function Pair($g, $r, $t, $e) {
  if ($g2r.ContainsKey($g.addr) -or $r2g.ContainsKey($r.key)) { return $false }
  if ($t -eq 'fuzzy' -and $fixedAddr[$g.addr]) { $script:rejected++; return $false }
  # script getters/setters look alike: a game handler (Class::get_member, set_member) and a DLL one
  # (Class::sobGetMember, sobSetMember) must be for the same member
  if ($g.name -match '::(get|set)_(\w+)$') {
    $gk = $Matches[1]; $gm = $Matches[2]
    if ($r.name -match '::sob(Get|Set)(\w+)$' -and ($Matches[1] -ne $gk -or $Matches[2] -ne $gm)) { $script:rejected++; return $false }
  }
  # method handlers too: play_member vs sobMember
  if ($g.name -match '::play_(\w+)$') {
    $gm = $Matches[1]
    if ($r.name -match '::sob(\w+)$' -and $Matches[1] -notmatch '^(Get|Set)') { $dm = $Matches[1].ToLower(); $gl = $gm.ToLower(); if (-not $dm.Contains($gl) -and -not $gl.Contains($dm)) { $script:rejected++; return $false } }
  }
  # fuzzy pairs must agree with a game class that is already named: the same class or one of its bases
  if ($t -eq 'fuzzy' -and $g.name -match '^(.+)::[^:]+$' -and $Matches[1] -notlike 'Class_*') {
    $gc = $Matches[1]
    $dc = if ($r.name -match '^(.+)::[^:]+$') { $Matches[1] } else { '' }
    $ok = $dc -and ($dc -eq $gc -or (Game-Chain $gc) -contains $dc -or $classAlias[$dc] -eq $gc)
    if (-not $ok) { $script:rejectedClass++; return $false }
  }
  $g2r[$g.addr] = $r.key; $r2g[$r.key] = $g.addr; $tier[$g.addr] = $t; $why[$g.addr] = $e; $true
}
function Near($a, $b, [double]$tol) { $m = [Math]::Max($a.n, $b.n); return $m -gt 0 -and [Math]::Abs($a.n - $b.n) -le [Math]::Max(1, $tol * $m) }
# unique-key matching over the functions still unmatched
function ByKey([string]$field, [string]$t, [scriptblock]$ok) {
  $gk = @{}; foreach ($x in $GameF) { if ($g2r.ContainsKey($x.addr)) { continue }; $k = $x.$field; if (-not $k) { continue }; if ($gk.ContainsKey($k)) { $gk[$k] = $null } else { $gk[$k] = $x } }
  $rk = @{}; foreach ($x in $RefF) { if ($r2g.ContainsKey($x.key)) { continue }; $k = $x.$field; if (-not $k) { continue }; if ($rk.ContainsKey($k)) { $rk[$k] = $null } else { $rk[$k] = $x } }
  $n = 0
  foreach ($k in @($gk.Keys)) { $g = $gk[$k]; $r = $rk[$k]; if ($g -and $r -and (& $ok $g $r)) { if (Pair $g $r $t "$field") { $n++ } } }
  $n
}
# callees of a matched pair, aligned: positions already explained (a matched callee pair, or the same import)
# anchor the two lists; between anchors, equally long gaps are paired position by position
function Same-Callee([string]$cg, [string]$cr, $r) {
  if ($cg -like '@*') {
    $k = $g2r[$cg.Substring(1)]; if (-not $k) { return $false }
    if ($cr -like '@*') { return $k -eq "$($r.bin)|$($cr.Substring(1))" }
    if ($cr -like 'X:*') { $t = $rByName[$cr.Substring(2)]; return [bool]($t -and $t.key -eq $k) }
  }
  $false
}
function Callees() {
  $n = 0
  foreach ($ga in @($g2r.Keys)) {
    $g = $gBy[$ga]; $r = $rBy[$g2r[$ga]]
    $A = $g.callees; $B = $r.callees; $la = $A.Count; $lb = $B.Count
    if ($la -eq 0 -or $lb -eq 0 -or $la * $lb -gt 40000) { continue }
    # longest common subsequence of explained positions
    $L = New-Object 'int[,]' ($la + 1), ($lb + 1)
    for ($i = $la - 1; $i -ge 0; $i--) { for ($j = $lb - 1; $j -ge 0; $j--) {
      if (Same-Callee $A[$i] $B[$j] $r) { $L[$i, $j] = $L[($i + 1), ($j + 1)] + 1 } else { $down = $L[($i + 1), $j]; $right = $L[$i, ($j + 1)]; $L[$i, $j] = [Math]::Max($down, $right) } } }
    $anchors = @(); $i = 0; $j = 0
    while ($i -lt $la -and $j -lt $lb) {
      if (Same-Callee $A[$i] $B[$j] $r) { $anchors += ,@($i, $j); $i++; $j++ }
      elseif ($L[($i + 1), $j] -ge $L[$i, ($j + 1)]) { $i++ } else { $j++ }
    }
    $anchors += ,@($la, $lb)
    $pi = 0; $pj = 0
    foreach ($an in $anchors) {
      if ($an[0] - $pi -eq $an[1] - $pj) {
        for ($k = 0; $k -lt $an[0] - $pi; $k++) {
          $cg = $A[$pi + $k]; $cr = $B[$pj + $k]
          if ($cg -notlike '@*') { continue }
          $gc = $gBy[$cg.Substring(1)]; if (-not $gc -or $g2r.ContainsKey($gc.addr)) { continue }
          $rc = $null
          if ($cr -like '@*') { $rc = $rBy["$($r.bin)|$($cr.Substring(1))"] } elseif ($cr -like 'X:*') { $rc = $rByName[$cr.Substring(2)] }
          if (-not $rc -or $r2g.ContainsKey($rc.key)) { continue }
          if ($gc.shape -ne $rc.shape -and -not (Near $gc $rc 0.25)) { continue }
          if (Pair $gc $rc 'calls' "callee $($pi + $k) of $($g.addr)~$($r.name)$(if ($la -ne $lb) { " (lists aligned, $la vs $lb calls)" })") { $n++ }
        }
      }
      $pi = $an[0] + 1; $pj = $an[1] + 1
    }
  }
  $n
}
function Callers() {
  # who calls each function, from which position
  $gCall = @{}; foreach ($x in $GameF) { for ($i = 0; $i -lt $x.callees.Count; $i++) { $c = $x.callees[$i]; if ($c -like '@*') { $k = $c.Substring(1); if (-not $gCall[$k]) { $gCall[$k] = @() }; $gCall[$k] += ,@($x.addr, $i) } } }
  $rCall = @{}; foreach ($x in $RefF) { for ($i = 0; $i -lt $x.callees.Count; $i++) { $c = $x.callees[$i]; if ($c -like '@*') { $k = "$($x.bin)|$($c.Substring(1))"; if (-not $rCall[$k]) { $rCall[$k] = @() }; $rCall[$k] += ,@($x.key, $i) } } }
  $n = 0
  foreach ($x in $GameF) {
    if ($g2r.ContainsKey($x.addr)) { continue }
    $cs = $gCall[$x.addr]; if (-not $cs) { continue }
    $cand = $null; $bad = $false
    foreach ($c in $cs) {
      if (-not $g2r.ContainsKey($c[0])) { $bad = $true; break }
      $rc = $rBy[$g2r[$c[0]]]; $t = $rc.callees[$c[1]]
      if (-not $t -or $t -notlike '@*') { $bad = $true; break }
      $k = "$($rc.bin)|$($t.Substring(1))"
      if ($cand -and $cand -ne $k) { $bad = $true; break }; $cand = $k
    }
    if ($bad -or -not $cand) { continue }
    $r = $rBy[$cand]; if (-not $r -or $r2g.ContainsKey($r.key)) { continue }
    if ($x.shape -ne $r.shape -and -not (Near $x $r 0.25)) { continue }
    if (Pair $x $r 'callers' "called like $($r.name) by $($cs.Count) matched caller(s)") { $n++ }
  }
  $n
}

# ---------- fuzzy tier: shared instruction 3-grams (loose tokens: registers abstracted), Dice score on
# distinct grams. A pair is taken when each is the other's best, the score is >= 0.35 (-MinScore 350), the
# runner-up on either side is at least 0.04 lower (-Margin 40), and the sizes are within 40%. -Evaluate tests
# the rule on the pairs found by the other tiers whose code differs: 0 wrong of 86-195 accepted at 0.55-0.20.
Add-Type -TypeDefinition @"
using System; using System.Collections.Generic;
public static class EngineFuzzy {
  public static ulong[] Grams(string tok) {
    if (string.IsNullOrEmpty(tok)) return new ulong[0];
    string[] p = tok.Split(' '); var set = new HashSet<ulong>();
    for (int i = 0; i + 2 < p.Length; i++) set.Add((Convert.ToUInt64(p[i], 16) << 32) | (Convert.ToUInt64(p[i + 1], 16) << 16) | Convert.ToUInt64(p[i + 2], 16));
    var a = new ulong[set.Count]; set.CopyTo(a); Array.Sort(a); return a;
  }
  // result[i] = { best j, score*1000, second score*1000 } for each A[i] against all B
  public static int[][] Best(List<ulong[]> A, List<ulong[]> B, int maxPost) {
    var idx = new Dictionary<ulong, List<int>>();
    for (int j = 0; j < B.Count; j++) foreach (var g in B[j]) { List<int> l; if (!idx.TryGetValue(g, out l)) idx[g] = l = new List<int>(); l.Add(j); }
    var res = new int[A.Count][]; var cnt = new Dictionary<int, int>();
    for (int i = 0; i < A.Count; i++) {
      cnt.Clear();
      foreach (var g in A[i]) { List<int> l; if (idx.TryGetValue(g, out l) && l.Count <= maxPost) foreach (var j in l) { int c; cnt.TryGetValue(j, out c); cnt[j] = c + 1; } }
      int bj = -1, bs = 0, ss = 0;
      foreach (var kv in cnt) {
        int sc = (int)(2000L * kv.Value / (A[i].Length + B[kv.Key].Length));
        if (sc > bs) { ss = bs; bs = sc; bj = kv.Key; } else if (sc > ss) ss = sc;
      }
      res[i] = new int[] { bj, bs, ss };
    }
    return res;
  }
}
"@
$gramCache = @{}
function Grams($x) { if (-not $gramCache.ContainsKey($x.key)) { $gramCache[$x.key] = [EngineFuzzy]::Grams($x.tok) }; ,$gramCache[$x.key] }
function Fuzzy-Pairs($gs, $rs) {
  $GL = [System.Collections.Generic.List[uint64[]]]::new(); foreach ($x in $gs) { $GL.Add((Grams $x)) }
  $RL = [System.Collections.Generic.List[uint64[]]]::new(); foreach ($x in $rs) { $RL.Add((Grams $x)) }
  $bg = [EngineFuzzy]::Best($GL, $RL, 60); $br = [EngineFuzzy]::Best($RL, $GL, 60)
  $out = @()
  for ($i = 0; $i -lt $gs.Count; $i++) {
    $j = $bg[$i][0]; if ($j -lt 0) { continue }
    if ($br[$j][0] -ne $i) { continue }
    $sc = $bg[$i][1]; if ($sc -lt $MinScore) { continue }
    if ($sc - $bg[$i][2] -lt $Margin -or $br[$j][1] - $br[$j][2] -lt $Margin) { continue }
    if (-not (Near $gs[$i] $rs[$j] 0.4)) { continue }
    $out += ,@($gs[$i], $rs[$j], $sc)
  }
  $out
}
function Fuzzy() {
  $gs = @($GameF | Where-Object { -not $g2r.ContainsKey($_.addr) -and $_.n -ge 10 })
  $rs = @($RefF | Where-Object { -not $r2g.ContainsKey($_.key) -and $_.n -ge 10 })
  $n = 0
  foreach ($p in Fuzzy-Pairs $gs $rs) { if (Pair $p[0] $p[1] 'fuzzy' ("{0:N2} of instruction 3-grams shared" -f ($p[2] / 1000))) { $n++ } }
  $n
}
$log = @()
# seed tier: a game function that already carries a DLL export's exact Class::name (unique across the three DLLs),
# from vtable slot alignment, overrides or script evidence, is that function when the sizes are within 50%.
# The seeds then anchor the calls/callers tiers. Not used with -Evaluate (it tests the other tiers).
if (-not $Evaluate) {
  $seeds = 0
  foreach ($g in $GameF) {
    if ($fixedAddr[$g.addr] -or $g.name -notmatch '^[A-Za-z_]\w*(<\w+>)?::~?[A-Za-z_]\w*$') { continue }
    $r = $rByName[$g.name]; if (-not $r -or -not (Near $g $r 0.5)) { continue }
    if (Pair $g $r 'seed' 'the game function already has this name (vtable slot alignment, override or script evidence)') { $seeds++ }
  }
  $log += "seeds: $seeds"
}
for ($round = 1; $round -le 12; $round++) {
  $a = ByKey 'full' 'exact' { param($g, $r) $g.n -ge 6 }
  $b = ByKey 'strings' 'strings' { param($g, $r) Near $g $r 0.3 }
  $c = ByKey 'shape' 'shape' { param($g, $r) $g.n -ge 12 }
  $d = Callees
  $e = Callers
  $z = if ($a + $b + $c + $d + $e -eq 0 -and -not $Evaluate) { Fuzzy } else { 0 }
  $log += "round $round`: exact $a, strings $b, shape $c, calls $d, callers $e, fuzzy $z"
  if ($a + $b + $c + $d + $e + $z -eq 0) { break }
}
if ($Evaluate) {
  # how often would the fuzzy rule pick the known partner? Test on matched pairs whose code differs
  # (all tiers but exact), against all functions on both sides, matched or not
  $known = @($g2r.Keys | Where-Object { $tier[$_] -ne 'exact' })
  $gs = @($GameF | Where-Object { $_.n -ge 10 }); $rs = @($RefF | Where-Object { $_.n -ge 10 })
  $ok = 0; $wrong = 0; $bad = @()
  foreach ($p in Fuzzy-Pairs $gs $rs) {
    if ($known -notcontains $p[0].addr) { continue }
    if ($g2r[$p[0].addr] -eq $p[1].key) { $ok++ } else { $wrong++; $bad += "$($p[0].addr) $($p[0].name): fuzzy $($p[1].name), known $($rBy[$g2r[$p[0].addr]].name)" }
  }
  $eligible = @($known | Where-Object { $gBy[$_].n -ge 10 }).Count
  "EVALUATE: of $eligible known non-identical pairs (>= 10 instructions), fuzzy accepts $($ok + $wrong): $ok right, $wrong wrong"
  $bad | Select-Object -First 15
  return
}
$isReal = { param($n) $n -notmatch '^(FUN_|thunk_|Unwind|LAB_|caseD|switchD)' -and $n -notmatch '::FUN_' }
$rows = foreach ($ga in $g2r.Keys) {
  $g = $gBy[$ga]; $r = $rBy[$g2r[$ga]]
  [pscustomobject]@{ game = $ga; gameName = $g.name; gameAuto = [bool]($g.name -match '(^|::)(FUN_|vf\d+$|ctor_or_dtor$)' -or $g.plate -like 'Auto name (*'); dll = $r.bin; dllAddr = $r.addr
    dllName = $r.name; dllReal = [bool](& $isReal $r.name); tier = $tier[$ga]; ninstr = "$($g.n)/$($r.n)"; evidence = $why[$ga]; signature = $(if ($r.plate -match '^(public|protected|private|virtual)?[^*]*?:') { $r.plate } else { '' }) }
}
$rows = $rows | Sort-Object game
$rows | Export-Csv (Join-Path $dir 'matches.tsv') -Delimiter "`t" -NoTypeInformation
$log
"pairs rejected for different script members: $rejected; fuzzy pairs rejected for another class: $rejectedClass"
"matched $($rows.Count) of $($GameF.Count) game functions ({0:P1}); with a real DLL name: $(@($rows | ? dllReal).Count); tiers: " -f ($rows.Count / $GameF.Count) + (($rows | Group-Object tier | ForEach-Object { "$($_.Name) $($_.Count)" }) -join ', ')
"by DLL: " + (($rows | Group-Object dll | ForEach-Object { "$($_.Name) $($_.Count)" }) -join ', ')
"DLL functions matched: " + (($bins | ForEach-Object { $b = $_; $t = @($RefF | ? bin -eq $b).Count; $m = @($rows | ? dll -eq $b).Count; "$b $m/$t" }) -join ', ')
