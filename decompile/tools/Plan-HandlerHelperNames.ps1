# Role names for helpers that exist only to serve one script handler. A function with an automatic name whose only
# caller (thunks followed by name) is a script handler set_X / get_X / play_X gets <prefix>_SetX / _GetX / _X, where
# <prefix> is the class's prefix in 4th Grade's vocabulary (dgtAnswer, gtAnswer, stack, char, ...), the way cf4 names
# the helper of set_text1OffsetX dgtAnswer_SetText1Offset. The handler must be short (at most -MaxLines statements),
# so that the helper does the handler's work rather than being one step among many.
# Read-only: writes notes\classes\handler_helper_names.plan.tsv (expect/class filled from the export).
param([string]$Root = (Split-Path $PSScriptRoot -Parent), [int]$MaxLines = 8)
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$prefix = @{ RDoubleGraphicTextAnswer = 'dgtAnswer'; RGraphicTextAnswer = 'gtAnswer'; RGraphicAnswer = 'gAnswer'; RTextAnswer = 'tAnswer'; RAnswer = 'answer'
  RStackingContainer = 'stack'; RAttributeContainer = 'attrContainer'; RGridContainer = 'grid'; RVerticalContainer = 'vContainer'; RContainer = 'container'
  RCharacter = 'char'; RDialog = 'dialog'; RPuzzle = 'puzzle'; RLapTrap = 'laptrap'; RBackPack = 'backpack'; RScenePort = 'scene'; RText = 'text'
  RAnimation = 'anim'; OMAnimation = 'anim'; RSmackerMovie = 'movie'; RSndWave = 'wave'; RHotSpot = 'hotspot'; RPButton = 'pbutton'; RGraph = 'graph'
  RIWS2Map = 'iws2map'; RVMASimulator = 'vma'; OMTrinket = 'trinket'; OMMultiTrinket = 'multi' }
$t = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$f = @{}; $addrOf = @{}; $dup = @{}
foreach ($m in [regex]::Matches($t, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')) {
  if ($m.Groups[3].Success) { continue }
  $n = $m.Groups[1].Value; $b = $m.Groups[4].Value -replace '(?s)/\*.*?\*/', ''
  $cls = [regex]::Match($b, '([\w<>]+)::' + [regex]::Escape($n) + '\s*(\(|\r?$)', 'Multiline').Groups[1].Value; if (-not $cls) { $cls = 'Global' }
  $i = $b.IndexOf('{'); $body = if ($i -ge 0) { $b.Substring($i) } else { '' }
  if ($addrOf[$n]) { $dup[$n] = 1 }; $addrOf[$n] = $m.Groups[2].Value
  $f[$m.Groups[2].Value] = [pscustomobject]@{ a = $m.Groups[2].Value; n = $n; cls = $cls; body = $body
    calls = @([regex]::Matches($body, '(?:[\w<>]+::)?([A-Za-z_]\w*)\s*\(') | ForEach-Object { $_.Groups[1].Value } | Select-Object -Unique)
    stmts = ([regex]::Matches($body, ';')).Count }
}
$callers = @{}
foreach ($x in $f.Values) { foreach ($c in $x.calls) { if (-not $callers[$c]) { $callers[$c] = [System.Collections.Generic.List[string]]::new() }; $callers[$c].Add($x.a) } }
$taken = @{}; foreach ($x in $f.Values) { $taken["$($x.cls)::$($x.n)"] = 1 }
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`texpect`tclass`tname`tevidence")
foreach ($x in ($f.Values | Sort-Object a)) {
  if ($x.n -notmatch $auto -or $dup[$x.n]) { continue }
  $cs = @($callers[$x.n] | Select-Object -Unique); if ($cs.Count -ne 1) { continue }
  $h = $f[$cs[0]]; if ($h.n -notmatch '^(set|get|play)_([A-Za-z]\w*)$') { continue }
  $verb = $Matches[1]; $what = $Matches[2]
  if ($h.stmts -gt $MaxLines) { continue }
  $cls = if ($x.cls -ne 'Global') { $x.cls } else { $h.cls }
  $p = $prefix[$cls]; if (-not $p) { continue }
  $cap = $what.Substring(0, 1).ToUpper() + $what.Substring(1)
  $new = switch ($verb) { 'set' { "${p}_Set$cap" } 'get' { "${p}_Get$cap" } 'play' { "${p}_$cap" } }
  if ($taken["$($x.cls)::$new"] -or $taken["$cls::$new"]) { continue }
  $taken["$cls::$new"] = 1
  $out.Add("$($x.a)`t$($x.cls)::$($x.n)`t$($x.cls)`t$new`trole name: the only caller is the script handler $($h.cls)::$($h.n) ($($h.stmts) statements), which hands its work to it; named in 4th Grade's style (cf4 dgtAnswer_SetText1Offset serves set_text1OffsetX)")
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\handler_helper_names.plan.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"planned: $($out.Count - 1) -> notes\classes\handler_helper_names.plan.tsv"
