# Names MSVC static-object code from its shape (role names, marked as such in the evidence):
#   X_StaticInit       - whole body Action::registerAction("X", creator): the constructor of the static object that
#                        registers action type X (4th Grade calls three of these MovieAction_StaticInit, ...)
#   X::creator         - the creator passed there (X_creator when the game has no class X)
#   static_init_<obj>  - whole body "ctor(); registrar();": the dynamic initializer of a static
#   atexit_register_<obj> / atexit_destroy_<obj> - for the action statics, whose destructor is empty (the others
#                        are named by atexit_names.plan.tsv from the object their destructor touches)
# Only functions with automatic names are renamed. Input: the export. Output: notes\classes\static_init_names.plan.tsv
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$nm = @{}; $body = @{}; $full = @{}
foreach ($s in [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(  \(thunk\))?\r?\n(.*?)(?=^// ---- |\z)')) {
  if ($s.Groups[3].Value) { continue }
  $a = $s.Groups[2].Value; $n = $s.Groups[1].Value; $nm[$a] = $n
  $b = $s.Groups[4].Value -replace '(?s)/\*.*?\*/', ''
  $body[$a] = ([regex]::Match($b, '(?s)\{(.*)\}').Groups[1].Value -replace '\s+', ' ').Trim()
  $sig = [regex]::Match($b, '(?m)^[^\r\n{]*?\b(\w+)::' + [regex]::Escape($n) + '\(')
  $full[$a] = if ($sig.Success) { "$($sig.Groups[1].Value)::$n" } else { "Global::$n" }
}
$byName = @{}; foreach ($a in $nm.Keys) { if (-not $byName.ContainsKey($nm[$a])) { $byName[$nm[$a]] = $a } else { $byName[$nm[$a]] = 'dup' } }
$classes = @{}
foreach ($x in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $classes[$x.name] = 1 }
foreach ($x in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $classes[$x.new] = 1 }
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_)'
$rows = [ordered]@{}
function Add($a, $cls, $n, $e) {
  if (-not $a -or $a -eq 'dup' -or $rows.Contains($a) -or $nm[$a] -notmatch $auto) { return }
  $rows[$a] = "$a`t$($full[$a])`t$cls`t$n`t$e"
}
$obj = @{}
foreach ($a in @($nm.Keys)) {
  if ($body[$a] -match '^Action::registerAction\(s_(\w+?)_[0-9a-f]{8},(?:(\w+)::)?(\w+)\); return;$') {
    $X = $Matches[1]; $cr = $Matches[3]
    Add $a 'Global' "${X}_StaticInit" "role name (as 4th Grade's MovieAction_StaticInit, EmptyAction_StaticInit, SoundAction_StaticInit): its whole body is Action::registerAction(`"$X`", creator), the constructor of the static object that registers action type $X"
    $ca = $byName[$cr]
    if ($classes[$X]) { Add $ca $X 'creator' "registered as the creator of action type `"$X`" by Action::registerAction in $a" }
    else { Add $ca 'Global' "${X}_creator" "registered as the creator of action type `"$X`" by Action::registerAction in $a (the game has no class $X)" }
    $obj[$a] = "${X}_static"
  }
}
foreach ($a in @($nm.Keys)) {
  if ($body[$a] -notmatch '^(\w+)\(\); (\w+)\(\); return;$') { continue }
  $ctor = $Matches[1]; $i1 = $byName[$ctor]; $i2 = $byName[$Matches[2]]
  if (-not $i2 -or $i2 -eq 'dup') { continue }
  $o = $null
  if ($nm[$i2] -match '^atexit_register_(\w+)$') { $o = $Matches[1] }
  elseif ($body[$i2] -match '^_atexit\(0x([0-9a-f]+)\); return;$' -and $obj[$i1]) {
    $cb = $Matches[1].PadLeft(8, '0'); $o = $obj[$i1]
    Add $i2 'Global' "atexit_register_$o" "role name: its whole body is _atexit($cb), registering the empty destructor of the static $o; called by the static initializer $a after the constructor $i1"
    Add $cb 'Global' "atexit_destroy_$o" "role name: the empty destructor of the static $o, registered with _atexit by $i2"
  }
  if ($o) { Add $a 'Global' "static_init_$o" "role name: MSVC dynamic initializer of the static ${o}: calls its constructor ($ctor) then registers its destructor ($($nm[$i2]))" }
}
# the constructors called first by static_init_<obj>:
#   OMSR::OMSR(&static, "X", X::factory)  -> X_StaticInit (the script class registration of X), and the static's
#   functions named after OMSR_<addr> are renamed to X_OMSR; any other automatic name -> static_ctor_<obj>
$ren = @{}
foreach ($a in @($nm.Keys)) {
  if ($nm[$a] -notmatch '^static_init_(\w+)$') { continue }
  $o = $Matches[1]
  if ($body[$a] -notmatch '^(\w+)\(\);') { continue }
  $ca = $byName[$Matches[1]]; if (-not $ca -or $ca -eq 'dup') { continue }
  if ($body[$ca] -match '^OMSR::OMSR\(\(OMSR \*\)&DAT_([0-9a-f]{8}),s_\w+?_[0-9a-f]{8}, ?(\w+)::factory\); return;$') {
    $X = $Matches[2]
    Add $ca 'Global' "${X}_StaticInit" "role name: its whole body is OMSR::OMSR(&DAT_$($Matches[1]), `"$X`", $X::factory), constructing the static that registers script class $X; called by $($nm[$a])"
    if ($o -eq "OMSR_$($Matches[1])") { $ren[$o] = "${X}_OMSR" }
  } else {
    Add $ca 'Global' "static_ctor_$o" "role name: the constructor of the static $o, called first by its dynamic initializer $($nm[$a])"
  }
}
foreach ($a in @($nm.Keys)) {
  if ($nm[$a] -match '^(static_init|atexit_register|atexit_destroy)_(OMSR_[0-9a-f]{8})$' -and $ren[$Matches[2]] -and -not $rows.Contains($a)) {
    $rows[$a] = "$a`tGlobal::$($nm[$a])`tGlobal`t$($Matches[1])_$($ren[$Matches[2]])`trole name: the static $($Matches[2]) is the OMSR script class registration of $($ren[$Matches[2]] -replace '_OMSR$','') (its constructor passes that name and factory)"
  }
}
$p = Join-Path $Root 'notes\classes\static_init_names.plan.tsv'
[IO.File]::WriteAllLines($p, [string[]](@("address`texpect`tclass`tname`tevidence") + @($rows.Values)), (New-Object Text.UTF8Encoding $false))
"planned: $($rows.Count) -> $p"
