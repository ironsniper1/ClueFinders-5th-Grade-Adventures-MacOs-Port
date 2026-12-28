# Script members registered through an inline-built link (local.field_0x10 = fn, or OMLinkToObj<T>(&local, this, fn, ..))
# rather than through a named constructor call. For each sobAddDataProperty(this, NAME, setterLink, getterLink),
# sobAddMethodProperty(this, NAME, link) the linked function gets set_NAME / get_NAME / play_NAME when it still has an
# automatic name. In OMTrinket (the engine class, whose own getters are sobGetTag etc.) getters are sobGet<Name>.
# Read-only: writes notes\classes\inline_link_names.plan.tsv for review.
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$auto = '^(uses_|call_|calls_|helper_|leaf_|part_of_|callback_of_|str_|get_field_|set_field_|return_|do_nothing|vf\d|ctor_or_dtor|FUN_|thunk_|wrap_|api_|derived_slot_)'
$c = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
# strings from the EXE for &DAT_ names
$b = [IO.File]::ReadAllBytes((Join-Path $Root 'bin\5THAD32.EXE'))
$pe = [BitConverter]::ToInt32($b, 0x3c); $ns = [BitConverter]::ToUInt16($b, $pe + 6); $oh = [BitConverter]::ToUInt16($b, $pe + 20)
$ib = [BitConverter]::ToUInt32($b, $pe + 24 + 28); $st = $pe + 24 + $oh
function Get-Off([uint32]$va) { for ($i = 0; $i -lt $ns; $i++) { $o = $st + 40 * $i; $vs = [BitConverter]::ToUInt32($b, $o + 12); $sz = [BitConverter]::ToUInt32($b, $o + 16); $raw = [BitConverter]::ToUInt32($b, $o + 20); $rva = $va - $ib; if ($rva -ge $vs -and $rva -lt $vs + $sz) { return [int]($raw + $rva - $vs) } }; -1 }
function Read-CStr([uint32]$va) { $p = Get-Off $va; if ($p -lt 0) { return $null }; $e = $p; while ($e -lt $b.Length -and $b[$e] -ne 0 -and $e - $p -lt 64) { $e++ }; $s = [Text.Encoding]::ASCII.GetString($b, $p, $e - $p); if ($s -match '^[A-Za-z_][\w]*$') { $s } else { $null } }
function Resolve-Name([string]$t) {
  $t = $t.Trim()
  if ($t -match '^s_(\w+?)_[0-9a-f]{8}$') { return $Matches[1] }
  if ($t -match '^&DAT_([0-9a-f]{8})$') { return Read-CStr ([Convert]::ToUInt32($Matches[1], 16)) }
  if ($t -match '^PTR_s_(\w+?)_[0-9a-f]{8}$') { return $Matches[1] }
  if ($t -match '^PTR_DAT_([0-9a-f]{8})$') { $p = Get-Off ([Convert]::ToUInt32($Matches[1], 16)); if ($p -lt 0) { return $null }; return Read-CStr ([BitConverter]::ToUInt32($b, $p)) }
  $null
}
$heads = @{}; foreach ($m in [regex]::Matches($c, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})\r?$')) { $heads[$m.Groups[1].Value] = $m.Groups[2].Value }
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("address`texpect`tclass`tname`tevidence")
$seen = @{}
foreach ($s in [regex]::Matches($c, '(?ms)^// ---- (registerScriptMembers|sobAssignProperties) @ ([0-9a-f]{8})\r?\n(.*?)(?=^// ---- |\z)')) {
  $body = ($s.Groups[3].Value -replace '(?s)/\*.*?\*/', '') -replace '\s+', ' '
  $cls = [regex]::Match($body, '([\w<>]+)::(?:registerScriptMembers|sobAssignProperties)\s*\(').Groups[1].Value
  $link = @{}
  $stmts = $body -split ';'
  foreach ($x in $stmts) {
    $m = [regex]::Match($x, '(\w+)\.field_0x10 = (?:\([^)]*\))?\s*(?:[\w<>]+::)?(\w+)\s*$'); if ($m.Success) { $link[$m.Groups[1].Value] = $m.Groups[2].Value; continue }
    $m = [regex]::Match($x, '(\w+) = \(void \*\)OMLinkToObj<[^>]+>::OMLinkToObj \(&(\w+),this,(?:[\w<>]+::)?(\w+)'); if (-not $m.Success) { $m = [regex]::Match($x, '(\w+) = \(void \*\)OMLinkToObj<[^>]+>::OMLinkToObj\s*\(&(\w+),this,(?:[\w<>]+::)?(\w+)') }
    if ($m.Success) { $link[$m.Groups[1].Value] = $m.Groups[3].Value; $link[$m.Groups[2].Value] = $m.Groups[3].Value; continue }
    $m = [regex]::Match($x, 'sobAdd(Data|Method)Property\s*\(\(OMScriptableObject \*\)this,([^,]+),(.*)\)\s*$')
    if (-not $m.Success) { continue }
    $kind = $m.Groups[1].Value; $nm = Resolve-Name $m.Groups[2].Value; if (-not $nm) { continue }
    $args = @($m.Groups[3].Value -split ',' | ForEach-Object { ($_.Trim() -replace '^\([^)]*\)', '' -replace '^&', '').Trim() })
    $pairs = @()
    if ($kind -eq 'Data') { $pairs += , @($args[0], 'set'); if ($args.Count -gt 1) { $pairs += , @($args[1], 'get') } } else { $pairs += , @($args[0], 'play') }
    foreach ($q in $pairs) {
      $fn = $link[$q[0]]; if (-not $fn) { continue }
      if ($fn -notmatch $auto) { continue }
      $addr = $heads[$fn]; if (-not $addr -or $seen[$addr]) { continue }
      $new = if ($cls -eq 'OMTrinket' -and $q[1] -eq 'get') { 'sobGet' + $nm.Substring(0, 1).ToUpper() + $nm.Substring(1) } else { "$($q[1])_$nm" }
      $role = @{ set = 'setter'; get = 'getter'; play = 'method' }[$q[1]]
      $seen[$addr] = 1
      $out.Add("$addr`t?::$fn`t?`t$new`t$cls::$($s.Groups[1].Value) registers it as the $role of script $(if($kind -eq 'Data'){'property'}else{'method'}) '$nm' (sobAdd${kind}Property, link built inline)")
    }
  }
}
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\inline_link_names.plan.tsv'), [string[]]$out, (New-Object Text.UTF8Encoding $false))
"planned: $($out.Count - 1) -> notes\classes\inline_link_names.plan.tsv (expect/class still '?': fill from the export)"
