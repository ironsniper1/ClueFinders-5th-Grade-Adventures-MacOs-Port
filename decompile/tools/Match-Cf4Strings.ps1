# Pairs 5th Grade functions with 4th Grade ones by the strings they use. 4th Grade was built by Borland and 5th
# Grade by MSVC, so their code differs; string references survive any compiler. A function's key is the sorted
# set of string labels it references (s_<text>_<addr> and PTR_s_<text>_<addr>, the text part only) and its inline
# "..." literals. A pair is made when a key belongs to exactly one function in each game.
# Input: output\5THAD32.EXE\5THAD32.EXE.c and cf4\decomp\notes\coverage\4THADV32.EXE.c (read only).
# Output: notes\ref_cf4\string_matches.tsv (cf5 addr, cf5 name, cf4 addr, cf4 name, strings)
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [string]$Cf4 = "$env:CF4_DECOMP\notes\coverage\4THADV32.EXE.c")
$ErrorActionPreference = 'Stop'
function Keys([string]$path) {
  $c = [IO.File]::ReadAllText($path)
  $r = @{}
  foreach ($s in [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(?:  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')) {
    if ($s.Value -match '^// ---- \S+ @ [0-9a-f]{8}  \(thunk\)') { continue }
    $b = $s.Groups[3].Value -replace '(?s)/\*.*?\*/', ''
    $set = [System.Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
    foreach ($m in [regex]::Matches($b, '\bs_(\w+?)_[0-9a-f]{8}\b')) { [void]$set.Add($m.Groups[1].Value) }
    foreach ($m in [regex]::Matches($b, '"((?:[^"\\]|\\.){2,})"')) { [void]$set.Add(($m.Groups[1].Value -replace '[^A-Za-z0-9]', '_')) }
    if ($set.Count -eq 0) { continue }
    $r[$s.Groups[2].Value] = [pscustomobject]@{ addr = $s.Groups[2].Value; name = $s.Groups[1].Value; key = ($set -join '|') }
  }
  $r
}
$k5 = Keys (Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c')
$k4 = Keys $Cf4
function Uniq($h) { $g = @{}; foreach ($x in $h.Values) { if ($g.ContainsKey($x.key)) { $g[$x.key] = $null } else { $g[$x.key] = $x } }; $g }
$u5 = Uniq $k5; $u4 = Uniq $k4
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("cf5`tcf5Name`tcf4`tcf4Name`tstrings")
foreach ($k in $u5.Keys) { $a = $u5[$k]; $b = $u4[$k]; if ($a -and $b) { $out.Add("$($a.addr)`t$($a.name)`t$($b.addr)`t$($b.name)`t$k") } }
$dir = Join-Path $Root 'notes\ref_cf4'; if (-not (Test-Path $dir)) { New-Item -ItemType Directory $dir | Out-Null }
[IO.File]::WriteAllLines((Join-Path $dir 'string_matches.tsv'), $out, (New-Object Text.UTF8Encoding $false))
"functions with strings: 5th Grade $($k5.Count), 4th Grade $($k4.Count); pairs by a unique string set: $($out.Count - 1)"
