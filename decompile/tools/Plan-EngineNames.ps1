# Turns the engine matches into a naming plan for the game project (scripts\ApplyEngineNames.java).
# Inputs: notes\engine_match\matches.tsv (tools\Match-EngineNames.ps1), classes.tsv (tools\Match-EngineClasses.ps1),
#         game.fp.tsv (current names and plate comments).
# Classes: an accepted Class_<vtable> gets the DLL class name. A game class that already has a script name keeps
#   it; when its matched methods all come from one other DLL class (RSmackerMovie = the launcher's RBinkMovie),
#   that DLL class's names are written with the game's class name.
# Functions matched to a real DLL name:
#   rename - while the game name is automatic (FUN_, vf<n>, ctor_or_dtor, or a NameAuto name, i.e. a plate that
#            starts "Auto name (" and has no later "Method name:"/"Function name:");
#   note   - otherwise (names from script registrations, commands, child objects): the name stays and the
#            engine name goes in the plate comment.
# Output: notes\engine_match\classes.plan.tsv (old, new, evidence) and names.plan.tsv (address, class, name, mode, note)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$dir = Join-Path $Root 'notes\engine_match'
$fp = @{}; foreach ($x in Import-Csv (Join-Path $dir 'game.fp.tsv') -Delimiter "`t") { $fp[$x.addr] = $x }
$m = @(Import-Csv (Join-Path $dir 'matches.tsv') -Delimiter "`t" | Where-Object dllReal -eq 'True')
$cls = Import-Csv (Join-Path $dir 'classes.tsv') -Delimiter "`t"
$rename = @{}; $dllToGame = @{}
$cp = [System.Collections.Generic.List[string]]::new(); $cp.Add("old`tnew`tevidence")
foreach ($c in $cls | Where-Object accept -eq 'True') {
  if ($c.gameName -like 'Class_*') {
    $rename[$c.gameName] = $c.dllClass; $dllToGame[$c.dllClass] = $c.dllClass
    $cp.Add("$($c.gameName)`t$($c.dllClass)`t$($c.reason) ($($c.agree) of $($c.matchedSlots) matched vtable slots agree with $($c.dll) ??_7$($c.dllClass)@@6B@)")
  } else { $dllToGame[$c.dllClass] = $c.gameName }
}
# named game classes whose matched methods come from one other DLL class
foreach ($g in $m | Where-Object { $_.gameName -match '^([A-Z]\w+)::' -and $_.gameName -notlike 'Class_*' } | Group-Object { ($_.gameName -split '::')[0] }) {
  $d = @($g.Group | Where-Object { $_.dllName -match '::' } | ForEach-Object { ($_.dllName -split '::')[0] } | Select-Object -Unique)
  if ($d.Count -eq 1 -and $d[0] -ne $g.Name -and $g.Count -ge 3 -and -not $dllToGame.ContainsKey($d[0])) { $dllToGame[$d[0]] = $g.Name; "class $($g.Name) is the DLLs' $($d[0]) ($($g.Count) methods): its names keep the game's class name" }
}
$np = [System.Collections.Generic.List[string]]::new(); $np.Add("address`tclass`tname`tmode`tnote")
$counts = @{ rename = 0; note = 0 }
foreach ($x in $m) {
  $f = $fp[$x.game]; $plate = $f.plate; $last = ($x.gameName -split '::')[-1]
  $auto = ($last -match '^(FUN_|vf\d+$|ctor_or_dtor$)' -or $plate -like 'Auto name (*') -and $plate -notmatch '(Method|Function) name:'
  if ($x.dllName -match '^(.+)::([^:]+)$') { $dc = $Matches[1]; $dn = $Matches[2] } else { $dc = '-'; $dn = $x.dllName }
  $gc = if ($dc -ne '-' -and $dllToGame.ContainsKey($dc)) { $dllToGame[$dc] } else { $dc }
  if ($gc -ne $dc) { if ($dn -eq $dc) { $dn = $gc } elseif ($dn -eq "~$dc") { $dn = "~$gc" } }
  $sig = if ($x.signature) { "; " + ($x.signature -replace '^/\*\s*|\s*\*/$', '') } else { '' }
  $note = "Engine name: $($x.dllName) in $($x.dll) @ $($x.dllAddr) (matched by $($x.tier), $($x.ninstr) instructions)$sig"
  $mode = if ($auto) { 'rename' } else { 'note' }
  $counts[$mode]++
  $np.Add("$($x.game)`t$gc`t$dn`t$mode`t$($note -replace "`t", ' ')")
}
# class names found from other evidence (game strings, 4th Grade RTTI): notes\classes\class_names.extra.tsv (old, new, evidence)
$xp = Join-Path $Root 'notes\classes\class_names.extra.tsv'
if (Test-Path $xp) { foreach ($x in Import-Csv $xp -Delimiter "`t") { if (-not $rename.ContainsKey($x.old)) { $rename[$x.old] = $x.new; $cp.Add("$($x.old)`t$($x.new)`t$($x.evidence)") } } }
# function names the game contradicts (applied by ApplyMethodFixes.java): notes\classes\method_names.fix.tsv; keep them as notes here
$fx = Join-Path $Root 'notes\classes\method_names.fix.tsv'
if (Test-Path $fx) {
  $fix = @{}; foreach ($x in Import-Csv $fx -Delimiter "`t") { $fix[$x.address] = $x }
  for ($i = 1; $i -lt $np.Count; $i++) { $q = $np[$i] -split "`t"; if ($fix.ContainsKey($q[0])) { $np[$i] = "$($q[0])`t$($fix[$q[0]].class)`t$($fix[$q[0]].name)`tnote`t$($q[4])" } }
}
[IO.File]::WriteAllLines((Join-Path $dir 'classes.plan.tsv'), $cp)
[IO.File]::WriteAllLines((Join-Path $dir 'names.plan.tsv'), $np)
"classes to rename: $($cp.Count - 1); functions: rename $($counts.rename), note only $($counts.note)"
