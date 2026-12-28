# Script properties registered through Property::Property(p, NAME, setterLink, getterLink, 1) with both links built
# inline on the stack: {vtable, 0, this, 0, handler}, so the handler sits 0x10 above the link's start
# (link local_28 -> handler local_18). Argument order: cf4's 4THADV32 passes 0 as the setter link of read-only
# properties (backpackItemPresent, missingItemSlot ...) and PTR_player_get_* in the second link, so arg 3 = setter,
# arg 4 = getter. The linked function gets set_NAME / get_NAME when it still has an automatic name.
# Read-only: writes notes\classes\property_names.plan.tsv for review.
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$heads = @{}; foreach ($m in [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})\r?$')) { $heads[$m.Groups[1].Value] = $m.Groups[2].Value }
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`texpect`tclass`tname`tevidence")
$seen = @{}
foreach ($s in [regex]::Matches($c, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})\r?\n(.*?)(?=^// ---- |\z)')) {
  $body = ($s.Groups[3].Value -replace '(?s)/\*.*?\*/', '') -replace '\s+', ' '
  if ($body -notmatch 'Property::Property\(') { continue }
  $sig = [regex]::Match($body, '__thiscall ([\w<>]+)::').Groups[1].Value
  $val = @{}; $vt = @{}
  foreach ($x in ($body -split ';')) {
    $m = [regex]::Match($x, '(local_[0-9a-f]+) = &vtable_OMLinkToObj<(\w+)>\s*$'); if ($m.Success) { $vt[$m.Groups[1].Value] = $m.Groups[2].Value; continue }
    $m = [regex]::Match($x, '(local_[0-9a-f]+) = (?:[\w<>]+::)?(\w+)\s*$'); if ($m.Success) { $val[$m.Groups[1].Value] = $m.Groups[2].Value; continue }
    $m = [regex]::Match($x, 'Property::Property\(\w+,s_(\w+?)_[0-9a-f]{8},(.*)\)\s*$'); if (-not $m.Success) { continue }
    $nm = $m.Groups[1].Value
    $a = @($m.Groups[2].Value -split ',' | ForEach-Object { ($_.Trim() -replace '^\([^)]*\)', '' -replace '^&', '').Trim() })
    $roles = @(@($a[0], 'set', 'setter'), @($a[1], 'get', 'getter'))
    foreach ($q in $roles) {
      if ($q[0] -notmatch '^local_([0-9a-f]+)$') { continue }
      $lk = $q[0]; $cls = $vt[$lk]; if (-not $cls) { continue }
      $h = 'local_' + ('{0:x}' -f ([Convert]::ToInt32($Matches[1], 16) - 0x10))
      $fn = $val[$h]; if (-not $fn -or $fn -notmatch $auto) { continue }
      $addr = $heads[$fn]; if (-not $addr -or $seen[$addr]) { continue }
      $seen[$addr] = 1
      $out.Add("$addr`t?::$fn`t$cls`t$($q[1])_$nm`t$($s.Groups[1].Value) registers it as the $($q[2]) of script property '$nm' (Property::Property arg $(if($q[1] -eq 'set'){3}else{4}), OMLinkToObj<$cls> built inline; cf4 order: arg 3 setter, arg 4 getter)")
    }
  }
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\property_names.plan.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"planned: $($out.Count - 1) -> notes\classes\property_names.plan.tsv (expect still '?': fill from the export)"
