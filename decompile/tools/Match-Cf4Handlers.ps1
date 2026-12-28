# Pairs helpers through script handlers that have the same name and class in both games (play_*, get_*, set_*,
# registerScriptMembers is skipped). For each such handler pair, the cf5 callees that still have automatic names
# (list A, in order of first call) are lined up with the cf4 callees that have a real name cf5 does not use yet
# (list B, same order), after dropping library and already-shared names. A and B are paired in order only when
# they have the same length; a cf5 function proposed for two different cf4 names (or the reverse) is dropped.
# Proposals still need reading: cf5 inlines some cf4 helpers, which shifts the lists.
# -AnyName: any function with the same real name and class in both games, not only script handlers.
# Read-only: writes notes\ref_cf4\handler_pairs.tsv (cf5 addr, cf5 name, cf4 name, handler, evidence).
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Cf4 = "$env:CF4_DECOMP\notes\coverage\4THADV32.EXE.c", [switch]$AnyName)
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$cf4auto = '^(FUN_|thunk_|LAB_|switchD|caseD|m_[0-9a-f]+|get_f[0-9A-F]+|set_f[0-9A-F]+|gets_f|sets_f|getpt_f|ReturnConst|Nop$|rtl_|msg_|symtab_|OMList_|__|operator_|_)'
$kw = '^(if|while|for|switch|return|sizeof|do|CONCAT\d+|SUB\d+|ZEXT\d+|SEXT\d+|CARRY\d|SBORROW\d|POPCOUNT)$'
function Read-Funcs([string]$file) {
  $t = [IO.File]::ReadAllText($file); $r = @{}; $byName = @{}
  foreach ($m in [regex]::Matches($t, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')) {
    $n = $m.Groups[1].Value; $a = $m.Groups[2].Value
    if ($m.Groups[3].Success) { continue }
    $b = $m.Groups[4].Value -replace '(?s)/\*.*?\*/', ''
    $cls = [regex]::Match($b, '([\w<>]+)::' + [regex]::Escape($n) + '\s*(\(|\r?$)', 'Multiline').Groups[1].Value
    if (-not $cls) { $cls = 'Global' }
    $i = $b.IndexOf('{'); if ($i -lt 0) { continue }
    $calls = [System.Collections.Generic.List[string]]::new()
    foreach ($c in [regex]::Matches($b.Substring($i), '(?:[\w<>]+::)?([A-Za-z_]\w*)\s*\(')) { $x = $c.Groups[1].Value; if ($x -notmatch $kw -and -not $calls.Contains($x)) { $calls.Add($x) } }
    $r["$cls::$n"] = [pscustomobject]@{ a = $addr; n = $n; cls = $cls; calls = $calls }
    if (-not $byName[$n]) { $byName[$n] = [System.Collections.Generic.List[string]]::new() }; $byName[$n].Add($a)
  }
  @{ f = $r; byName = $byName }
}
$five = Read-Funcs (Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'); $four = Read-Funcs $Cf4
$names5 = @{}; foreach ($k in $five.byName.Keys) { $names5[$k] = 1 }
$prop = @{}; $rev = @{}
foreach ($key in $five.f.Keys) {
  $f5 = $five.f[$key]; if ((-not $AnyName -and $f5.n -notmatch '^(play_|get_|set_)') -or $f5.n -match $auto -or $f5.n -match '^(registerScriptMembers|scalar_deleting_destructor|Clone)$') { continue }
  $f4 = $four.f[$key]; if (-not $f4) { continue }
  $listA = @($f5.calls | Where-Object { $_ -match $auto -and $five.byName[$_] -and $five.byName[$_].Count -eq 1 })
  $listB = @($f4.calls | Where-Object { $_ -notmatch $cf4auto -and -not $names5[$_] -and $four.byName[$_] })
  if ($listA.Count -eq 0 -or $listA.Count -ne $listB.Count) { continue }
  for ($i = 0; $i -lt $listA.Count; $i++) {
    $addr = $five.byName[$listA[$i]][0]; $e = "callee $($i+1) of $($listA.Count) unnamed in $key, where cf4's $key calls $($listB[$i])"
    if ($prop[$addr] -and $prop[$addr].cf4 -ne $listB[$i]) { $prop[$addr].bad = 1; continue }
    if ($rev[$listB[$i]] -and $rev[$listB[$i]] -ne $addr) { $prop[$rev[$listB[$i]]].bad = 1; $prop[$addr] = [pscustomobject]@{ a = $addr; n = $listA[$i]; cf4 = $listB[$i]; ev = $e; bad = 1 }; continue }
    if (-not $prop[$addr]) { $prop[$addr] = [pscustomobject]@{ a = $addr; n = $listA[$i]; cf4 = $listB[$i]; ev = $e; bad = 0 } }
    $rev[$listB[$i]] = $addr
  }
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("cf5`tcf5Name`tcf4Name`tevidence")
foreach ($p in ($prop.Values | Where-Object { -not $_.bad } | Sort-Object a)) { $out.Add("$($p.a)`t$($p.n)`t$($p.cf4)`t$($p.ev)") }
[IO.File]::WriteAllLines((Join-Path $Root 'notes\ref_cf4\handler_pairs.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"proposals: $($out.Count - 1) -> notes\ref_cf4\handler_pairs.tsv (conflicts dropped: $(@($prop.Values | Where-Object bad).Count))"
