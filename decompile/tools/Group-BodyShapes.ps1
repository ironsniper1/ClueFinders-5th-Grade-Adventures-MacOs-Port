# Groups functions with automatic names by the shape of their decompiled body: the body with names of
# variables, functions, labels, globals and casts replaced by placeholders. Template instantiations (OMList<T>)
# and other copied code show up as groups of identical shapes. Read-only.
# Output: notes\classes\body_shapes.tsv (shape id, members, size, representative address, representative body)
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [int]$MinMembers = 3, [int]$MaxLen = 3000)
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$secs = [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')
function Shape([string]$b) {
  $b = $b -replace '(?s)/\*.*?\*/', ''
  $i = $b.IndexOf('{'); if ($i -lt 0) { return $null }; $b = $b.Substring($i)
  $b = $b -replace '\([A-Za-z_][\w<>]*(?: [A-Za-z_][\w<>]*)? ?\**\)(?=[\w&*(])', ''   # casts (one or two words, then stars)
  $b = $b -replace '\b(?:[a-z]+Var\d+|local_\w+|param_\d+|in_\w+|extraout_\w+|unaff_\w+|this_\d+|this)\b', 'V'
  $b = $b -replace '\b(?:DAT|PTR|LAB|FUN|s|u)_\w+', 'G'
  $b = $b -replace '\b(?:[A-Za-z_]\w*::)?~?[A-Za-z_]\w*(?=\s*\()', 'F'               # every called name
  $b = $b -replace '\b(?:undefined\d?|int|uint|char|byte|short|ushort|bool|void|longlong|ulonglong|float10|double|float|code|DWORD|BOOL|HANDLE|LPVOID)\b', 'T'
  $b = $b -replace '\b[A-Z]\w*(?:<[^>]*>)?(?:_vtbl)?\b', 'T'                          # class and struct names
  $b = $b -replace '->\w+', '->f'
  $b = $b -replace '\s+', ' '
  return $b.Trim()
}
$groups = @{}
foreach ($s in $secs) {
  if ($s.Groups[3].Value) { continue }
  $n = $s.Groups[1].Value; if ($n -notmatch $auto) { continue }
  $a = $s.Groups[2].Value; if ([Convert]::ToInt64($a, 16) -ge 0x4a2000) { continue }
  $raw = $s.Groups[4].Value; if ($raw.Length -gt $MaxLen) { continue }
  $sh = Shape $raw; if (-not $sh) { continue }
  if (-not $groups[$sh]) { $groups[$sh] = [System.Collections.Generic.List[object]]::new() }
  $groups[$sh].Add([pscustomobject]@{ a = $a; n = $n; raw = $raw })
}
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("shape`tmembers`tlen`trep`tnames`tbody")
$k = 0
foreach ($g in ($groups.GetEnumerator() | Where-Object { $_.Value.Count -ge $MinMembers } | Sort-Object { -$_.Value.Count })) {
  $k++; $r = $g.Value[0]
  $body = (($r.raw -replace '(?s)/\*.*?\*/', '') -replace '\s+', ' ').Trim()
  $out.Add("S$k`t$($g.Value.Count)`t$($g.Key.Length)`t$($r.a)`t$((($g.Value | % { "$($_.a)=$($_.n)" }) -join ','))`t$body")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\body_shapes.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"groups with >= $MinMembers members: $k ($((($groups.Values | Where-Object { $_.Count -ge $MinMembers }) | Measure-Object -Property Count -Sum).Sum) functions) -> notes\classes\body_shapes.tsv"
