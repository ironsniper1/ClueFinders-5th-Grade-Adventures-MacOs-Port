# Names struct fields from the engine's own accessor names (after tools\Plan-EngineNames.ps1 named the game's
# copy of the engine). An accessor is a function whose whole body is one of:
#   getter   return this->[super_X.]field_0xN;              name (tr|gr|sob|bk)?Get<Field>  -> field
#            (also Is<Field> / Has<Field>, which keep the prefix: isVisible)
#   setter   this->[super_X.]field_0xN = param_1; return;   name (tr|gr|sob|bk)?Set<Field>  -> field
# and that carries an "Engine name:" plate (so the name is the DLL's, not ours). The field belongs to the
# struct named by the last super_X in the path, or the function's own class. Getters win over setters when
# they disagree; disagreements and fields that already have a name are reported, not planned.
# Output: notes\classes\engine_fields.plan.tsv (for scripts\ApplyFieldNames.java)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$heads = [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
$claims = @{}   # "struct|offset" -> list of @{ name; kind; fn; addr }
$path = '\(?this->((?:super_\w+\.|\(?super_\w+\)?\.)*)field_0x([0-9a-f]+)\)?'
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $short = $h.Groups[1].Value
  if ($short -notmatch '^(?:tr|gr|sob|bk)?(Get|Set|Is|Has)([A-Z]\w*)$') { continue }
  $verb = $Matches[1]; $rest = $Matches[2]
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $c.Length }
  $body = $c.Substring($h.Index, $end - $h.Index)
  if ($body -notmatch 'Engine name:') { continue }
  $code = [regex]::Replace($body, '(?s)/\*.*?\*/', '')
  $sig = [regex]::Match($code, '(?m)^[^\n/]*?\b(\w+)::' + [regex]::Escape($short) + '\s*\(')
  if (-not $sig.Success) { continue }
  $cls = $sig.Groups[1].Value
  $block = [regex]::Match($code, '(?s)\{\s*(.*?)\s*\}\s*$')
  if (-not $block.Success) { continue }
  $stmts = @($block.Groups[1].Value -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
  $m = $null; $kind = $null
  if ($verb -eq 'Set' -and $stmts.Count -le 2 -and ($stmts.Count -eq 1 -or $stmts[1] -eq 'return')) {
    $m = [regex]::Match($stmts[0], '^' + $path + ' = (?:\([\w *]+\))?param_1$'); $kind = 'set'
  } elseif ($verb -ne 'Set' -and $stmts.Count -eq 1) {
    $m = [regex]::Match($stmts[0], '^return (?:\([\w *]+\))?' + $path + '$'); $kind = 'get'
  }
  if (-not $m -or -not $m.Success) {
    # looser: exactly one field of this is touched, in the statement that uses param_1 (setter) or returns (getter)
    $refs = @([regex]::Matches($block.Groups[1].Value, $path) | ForEach-Object { $_.Groups[1].Value + '|' + $_.Groups[2].Value } | Select-Object -Unique)
    if ($refs.Count -ne 1) { continue }
    $hit = $stmts | Where-Object { $_ -match $path -and $(if ($verb -eq 'Set') { $_ -match '\bparam_1\b' } else { $_ -match '^return\b' }) } | Select-Object -First 1
    if (-not $hit) { continue }
    $m = [regex]::Match($hit, $path); $kind = $(if ($verb -eq 'Set') { 'set' } else { 'get' })
  }
  $supers = @([regex]::Matches($m.Groups[1].Value, 'super_(\w+)') | ForEach-Object { $_.Groups[1].Value })
  $struct = if ($supers.Count) { $supers[-1] } else { $cls }
  $off = '0x' + $m.Groups[2].Value
  $field = if ($verb -in 'Is', 'Has') { $verb.ToLower() + $rest } else { $rest.Substring(0, 1).ToLower() + $rest.Substring(1) }
  $k = "$struct|$off"
  if (-not $claims[$k]) { $claims[$k] = @() }
  $claims[$k] += @{ name = $field; kind = $kind; fn = "$cls::$short"; addr = $h.Groups[2].Value }
}
# fields that already have a name: read the struct definitions from the export's header part? Not available
# there, so ApplyFieldNames.java decides (it renames only field_0x<offset>).
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("struct`toffset`tname`tevidence")
$conflicts = @()
foreach ($k in $claims.Keys | Sort-Object) {
  $cl = $claims[$k]; $s, $o = $k -split '\|'
  $names = @($cl | ForEach-Object name | Select-Object -Unique)
  $pick = if ($names.Count -eq 1) { $names[0] } else {
    $g = @($cl | Where-Object kind -eq 'get' | ForEach-Object name | Select-Object -Unique)
    if ($g.Count -eq 1) { $g[0] } else { $null }
  }
  if ($names.Count -gt 1) { $conflicts += "$s $o`: " + (($cl | ForEach-Object { "$($_.name) ($($_.fn))" }) -join ', ') + $(if ($pick) { " -> $pick" } else { ' -> left' }) }
  if (-not $pick) { continue }
  $ev = "engine accessor: " + (($cl | ForEach-Object { "$(if ($_.kind -eq 'get') { 'read by' } else { 'stored by' }) $($_.fn) @ $($_.addr)" }) -join '; ')
  $out.Add("$s`t$o`t$pick`t$ev")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\engine_fields.plan.tsv'), $out)
"accessor fields planned: $($out.Count - 1) in $(@($out | Select-Object -Skip 1 | ForEach-Object { ($_ -split "`t")[0] } | Select-Object -Unique).Count) structs; name disagreements: $($conflicts.Count)"
$conflicts | Select-Object -First 20
