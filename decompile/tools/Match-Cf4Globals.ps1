# Pairs 5th Grade globals with 4th Grade globals, then carries 4th Grade names to one-line global getters and
# setters ("return DAT_x;", "DAT_x = param_1;") that still have automatic names. Read-only: writes a proposal list.
# Global pairs come from functions with the same real name in both games (unique in each): the ordered,
# de-duplicated lists of DAT_ globals each body uses are aligned by index when they have the same length.
# A global pair is kept only when every vote agrees (one partner on each side).
# Output: notes\ref_cf4\global_pairs.tsv, notes\ref_cf4\global_accessors.tsv (proposals to vet by hand)
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Cf4 = "$env:CF4_DECOMP\notes\coverage\4THADV32.EXE.c")
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_|m_|sub_)'
function Load([string]$path) {
  $c = [IO.File]::ReadAllText($path)
  $r = @{}
  foreach ($s in [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')) {
    if ($s.Groups[3].Value) { continue }
    $b = $s.Groups[4].Value -replace '(?s)/\*.*?\*/', ''
    $i = $b.IndexOf('{'); if ($i -lt 0) { continue }
    $sig = $b.Substring(0, $i); $b = $b.Substring($i)
    $n = $s.Groups[1].Value -replace '^[\w<>]+::', ''
    $g = [System.Collections.Generic.List[string]]::new()
    foreach ($m in [regex]::Matches($b, '\b(?:DAT|PTR|g_\w+?)_([0-9a-f]{8})\b')) { $v = $m.Groups[1].Value; if (-not $g.Contains($v)) { $g.Add($v) } }
    $body = ($b -replace '\s+', ' ').Trim()
    $r[$s.Groups[2].Value] = [pscustomobject]@{ addr = $s.Groups[2].Value; name = $n; globals = $g; body = $body; sig = ($sig -replace '\s+', ' ').Trim() }
  }
  $r
}
$F5 = Load (Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c')
$F4 = Load $Cf4
function Uniq($F) { $u = @{}; foreach ($f in $F.Values) { if ($u.ContainsKey($f.name)) { $u[$f.name] = $null } else { $u[$f.name] = $f } }; $u }
$U5 = Uniq $F5; $U4 = Uniq $F4
$votes = @{}
# function pairs: same real name (unique in both), same vtable slot, same unique strings
$fp = [System.Collections.Generic.List[object]]::new()
foreach ($n in $U5.Keys) { if ($n -match $auto) { continue }; $a = $U5[$n]; $b = $U4[$n]; if ($a -and $b) { $fp.Add(@($a, $b, $n)) } }
foreach ($file in 'vtable_pairs_all.tsv', 'string_matches.tsv') {
  $pth = Join-Path $Root "notes\ref_cf4\$file"; if (-not (Test-Path $pth)) { continue }
  foreach ($x in Import-Csv $pth -Delimiter "`t") { $a = $F5[$x.cf5]; $b = $F4[$x.cf4]; if ($a -and $b) { $fp.Add(@($a, $b, "$($a.name)~$($b.name)")) } }
}
$seen = @{}
foreach ($q in $fp) {
  $a = $q[0]; $b = $q[1]; $n = $q[2]
  if ($seen["$($a.addr)"]) { continue }; $seen["$($a.addr)"] = 1
  if ($a.globals.Count -eq 0 -or $a.globals.Count -ne $b.globals.Count) { continue }
  for ($k = 0; $k -lt $a.globals.Count; $k++) {
    $g5 = $a.globals[$k]; $g4 = $b.globals[$k]
    if (-not $votes[$g5]) { $votes[$g5] = @{} }
    if (-not $votes[$g5][$g4]) { $votes[$g5][$g4] = [System.Collections.Generic.List[string]]::new() }
    $votes[$g5][$g4].Add($n)
  }
}
$back = @{}; foreach ($g5 in $votes.Keys) { foreach ($g4 in $votes[$g5].Keys) { if (-not $back[$g4]) { $back[$g4] = @{} }; $back[$g4][$g5] = 1 } }
$pair = @{}; $out = [System.Collections.Generic.List[string]]::new(); $out.Add("cf5`tcf4`tvia")
foreach ($g5 in ($votes.Keys | Sort-Object)) {
  $c4 = @($votes[$g5].Keys); if ($c4.Count -ne 1) { continue }; if ($back[$c4[0]].Count -ne 1) { continue }
  $pair[$g5] = $c4[0]; $out.Add("$g5`t$($c4[0])`t$(($votes[$g5][$c4[0]] | Select-Object -First 3) -join ',')")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\ref_cf4\global_pairs.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"global pairs: $($pair.Count)"
# one-line accessors: kind + global
function Acc($f) {
  $m = [regex]::Match($f.body, '^\{ return \(?\w*\s*\**\)?\s*&?(?:DAT|PTR|g_\w+?)_([0-9a-f]{8}); \}$'); if ($m.Success) { return @('get', $m.Groups[1].Value) }
  $m = [regex]::Match($f.body, '^\{ (?:DAT|PTR|g_\w+?)_([0-9a-f]{8}) = \(?[\w ]*\**\)?\s*param_1; return; \}$'); if ($m.Success) { return @('set', $m.Groups[1].Value) }
  $null
}
$acc4 = @{}; foreach ($f in $F4.Values) { if ($f.name -match $auto) { continue }; $k = Acc $f; if ($k) { $key = "$($k[0]):$($k[1])"; if ($acc4.ContainsKey($key)) { $acc4[$key] = $null } else { $acc4[$key] = $f } } }
$po = [System.Collections.Generic.List[string]]::new(); $po.Add("cf5`tcurrent`tcf4`tname`tkind`tglobal5`tglobal4`tvia")
foreach ($f in ($F5.Values | Sort-Object addr)) {
  if ($f.name -notmatch $auto) { continue }; $k = Acc $f; if (-not $k) { continue }
  $g4 = $pair[$k[1]]; if (-not $g4) { continue }
  $t = $acc4["$($k[0]):$g4"]; if (-not $t) { continue }
  $po.Add("$($f.addr)`t$($f.name)`t$($t.addr)`t$($t.name)`t$($k[0])`t$($k[1])`t$g4`t$(($votes[$k[1]][$g4] | Select-Object -First 3) -join ',')")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\ref_cf4\global_accessors.tsv'), [string[]]$po, (New-Object Text.UTF8Encoding $false))
"accessor proposals: $($po.Count - 1) -> notes\ref_cf4\global_accessors.tsv"
