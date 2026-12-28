# Plans script-handler names for a launcher binary (TLCLauncher.exe, TLCLLShelldll.dll) from its C export.
# The launcher uses the engine's real API (names from the DLL exports):
#   OMSR::OMSR(&rec, "RClass", factory)                                   class
#   OMScriptableObject::sobAddMethodProperty(obj, "name", &link)           method   -> Class::play_name
#   OMScriptableObject::sobAddDataProperty(obj, "name", &setLink, &getLink) property -> Class::set_name / get_name
#   OMScriptableObject::sobAddEventProperty(obj, "name")                   event (no handler)
#   YExtend("name", &link)                                                 bare command -> Command::name
# A link is built on the stack just before the call; its function pointer is stored 8 (OMLinkToFct),
# 0xc or 0x10 (member links) bytes into it, so the handler is the last function stored at that offset.
# The class of a registration function is the launcher class whose objects in start.mps use the most of
# its members (notes\script_api.json); the evidence column says how many.
# Output: notes\launcher\<binary>.names.plan.tsv for scripts\ApplyMethodNames.java (address, class, name, evidence)
#         notes\launcher\<binary>.registrations.tsv (every registration found)
param(
  [Parameter(Mandatory)][string]$Binary,
  [string]$Root = (Split-Path $PSScriptRoot -Parent)
)
$ErrorActionPreference = 'Stop'
$cPath = Join-Path $Root "output\$Binary\$Binary.c"
$text = [IO.File]::ReadAllText($cPath)
$b = [IO.File]::ReadAllBytes((Join-Path $Root "bin\$Binary"))
function U16($o) { [BitConverter]::ToUInt16($b, $o) }
function U32($o) { [BitConverter]::ToUInt32($b, $o) }
$pe = U32 0x3c; $opt = $pe + 24; $imageBase = U32 ($opt + 28); $nsec = U16 ($pe + 6); $optSize = U16 ($pe + 20)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $s = $opt + $optSize + 40 * $i; [pscustomobject]@{ va = U32 ($s + 12); size = [Math]::Max((U32 ($s + 8)), (U32 ($s + 16))); raw = U32 ($s + 20) } }
function Read-Str([uint32]$va) {
  $rva = $va - $imageBase
  foreach ($s in $secs) { if ($rva -ge $s.va -and $rva -lt $s.va + $s.size) { $o = [int]($rva - $s.va + $s.raw); $e = $o; while ($b[$e] -ne 0) { $e++ }; return [Text.Encoding]::ASCII.GetString($b, $o, $e - $o) } }
  $null
}
$heads = [regex]::Matches($text, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
$addrOf = @{}
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $addrOf[$h.Groups[1].Value] = $h.Groups[2].Value
  # qualified name from the signature (a few lines below the header)
  $len = [Math]::Min(700, $(if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $text.Length }) - $h.Index)
  $m = [regex]::Match($text.Substring($h.Index, $len), '(?m)^(?!/\*)[^\n]*?\b(\w+::~?' + [regex]::Escape($h.Groups[1].Value) + ')\s*\(')
  if ($m.Success -and -not $addrOf.ContainsKey($m.Groups[1].Value)) { $addrOf[$m.Groups[1].Value] = $h.Groups[2].Value }
}
function Real-Addr([string]$fn) {   # thunk_FUN_004074e0 -> 004074e0; FUN_x -> x; other names via the headers
  if ($fn -match '^(?:thunk_)?FUN_([0-9a-f]{8})$') { return $Matches[1] }
  if ($addrOf.ContainsKey($fn)) { return $addrOf[$fn] }
  $null
}
function Str-Arg([string]$a) {
  if ($a -match '(?:s_\w+?_|DAT_)([0-9a-f]{8})') { return Read-Str ([Convert]::ToUInt32($Matches[1], 16)) }
  $null
}
function Off-Of([string]$v) { if ($v -match '_([0-9a-f]+)$') { [Convert]::ToInt32($Matches[1], 16) } else { $null } }

$regs = [System.Collections.Generic.List[object]]::new()
for ($i = 0; $i -lt $heads.Count; $i++) {
  $h = $heads[$i]; if ($h.Groups[3].Value -match 'thunk') { continue }
  $end = if ($i + 1 -lt $heads.Count) { $heads[$i + 1].Index } else { $text.Length }
  $body = $text.Substring($h.Index, $end - $h.Index)
  $fnAddr = $h.Groups[2].Value
  $selfCls = if ($body -match '(?m)^(?!/\*)[^\n]*?\b(\w+)::~?\w+\s*\(\w+ \*this') { $Matches[1] } else { '' }
  $owner = if ($body -match '(?m)^\w[^\n]*?\b(\w+)::sobAssignProperties\b') { $Matches[1] } else { '' }
  # stack slot (by offset) -> last function stored there, in statement order
  # links made by a helper: pOVar1 = (OMLink *)helper(&local_14,this,FN)
  $alias = @{}
  $stmts = [regex]::Matches($body, '(?s)(\w+) = \(OMLink \*\)[\w:]+\(&\w+,\w+,(?:\(\w+ \*\))?([\w:]+)\);|(\w+) = (?:\(code \*\))?((?:thunk_)?FUN_[0-9a-f]{8}|\w+::~?\w+|0x0|0|[A-Za-z_]\w*);|((?:OMSR::OMSR|OMScriptableObject::sobAdd(?:Method|Data|Event)Property|YExtend)\s*\((.*?)\)\s*;)')
  $slot = @{}
  foreach ($s in $stmts) {
    if ($s.Groups[1].Success -and $s.Value -match 'OMLink \*\)') { $v = $s.Groups[2].Value; if ($v -notmatch '::|FUN_' -and $selfCls -and $addrOf.ContainsKey("${selfCls}::$v")) { $v = "${selfCls}::$v" }; $alias[$s.Groups[1].Value] = $v; continue }
    if ($s.Groups[3].Success) {
      $v = $s.Groups[4].Value
      if ($v -eq '0') { $v = '0x0' }
      if ($v -notmatch '::|^(?:thunk_)?FUN_|^0x0$') { if ($v -match '^(this|param_\d+|local_\w+|p\w+Var\d+|[iu]Var\d+)$') { continue }; if ($selfCls -and $addrOf.ContainsKey("${selfCls}::$v")) { $v = "${selfCls}::$v" } }
      $o = Off-Of $s.Groups[3].Value; if ($null -ne $o) { $slot[$o] = $v }; continue
    }
    $call = $s.Groups[5].Value; $args = @($s.Groups[6].Value -split ',' | ForEach-Object { $_.Trim() })
    $linkFn = {
      param($a)
      if ($a -match '^(?:\(OMLink \*\))?(\w+)$' -and $alias.ContainsKey($Matches[1])) { return $alias[$Matches[1]] }
      if ($a -notmatch '&(\w+)') { return $null }
      $base = Off-Of $Matches[1]; if ($null -eq $base) { return $null }
      foreach ($d in 0xc, 0x10, 8) { $f = $slot[$base - $d]; if ($f -and $f -ne '0x0') { return $f } }
      $null
    }
    if ($call -like 'OMSR*') {
      $regs.Add([pscustomobject]@{ fn = $fnAddr; kind = 'class'; name = (Str-Arg $args[1]); setter = $null; getter = $null; handler = (Real-Addr ($args[2] -replace '^\(.*?\)', '')); sym = ($args[2] -replace '^\(.*?\)', ''); owner = $owner })
    } elseif ($call -like '*sobAddMethodProperty*') {
      $regs.Add([pscustomobject]@{ fn = $fnAddr; kind = 'method'; name = (Str-Arg $args[1]); setter = $null; getter = $null; handler = (Real-Addr (& $linkFn $args[2])); sym = (& $linkFn $args[2]); owner = $owner })
    } elseif ($call -like '*sobAddDataProperty*') {
      $regs.Add([pscustomobject]@{ fn = $fnAddr; kind = 'property'; name = (Str-Arg $args[1]); setter = (Real-Addr (& $linkFn $args[2])); getter = (Real-Addr (& $linkFn $args[3])); handler = $null; sym = ((& $linkFn $args[2]), (& $linkFn $args[3]) -join ' / '); owner = $owner })
    } elseif ($call -like '*sobAddEventProperty*') {
      $regs.Add([pscustomobject]@{ fn = $fnAddr; kind = 'flag'; name = (Str-Arg $args[1]); setter = $null; getter = $null; handler = $null; sym = ''; owner = $owner })
    } else {
      $regs.Add([pscustomobject]@{ fn = $fnAddr; kind = 'command'; name = (Str-Arg $args[0]); setter = $null; getter = $null; handler = (Real-Addr (& $linkFn $args[1])); sym = (& $linkFn $args[1]); owner = $owner })
    }
  }
}
$outDir = Join-Path $Root 'notes\launcher'; New-Item -ItemType Directory -Force $outDir | Out-Null
$regs | Export-Csv (Join-Path $outDir "$Binary.registrations.tsv") -Delimiter "`t" -NoTypeInformation

# owner class of each member-registration function, by use in start.mps
$api = Get-Content (Join-Path $Root 'notes\script_api.json') -Raw | ConvertFrom-Json
$classNames = @($regs | Where-Object kind -eq 'class' | ForEach-Object name)
$plan = [System.Collections.Generic.List[string]]::new(); $plan.Add("address`tclass`tname`tevidence")
$owners = @{}
foreach ($g in ($regs | Where-Object { $_.kind -in 'method', 'property', 'flag' } | Group-Object fn)) {
  $votes = @{}
  foreach ($c in $api.classes) {
    if ($classNames -notcontains $c.name) { continue }
    $used = @($c.members | Where-Object { $_.uses } | ForEach-Object name)
    $n = @($g.Group | Where-Object { $used -contains $_.name }).Count
    if ($n) { $votes[$c.name] = $n }
  }
  # each class's member registration is compiled right after its factory: take the nearest factory
  # (by address) and report the start.mps votes as a cross-check
  $fa = [Convert]::ToInt64($g.Name, 16)
  $near = $regs | Where-Object { $_.kind -eq 'class' -and $_.handler } |
    Sort-Object { [Math]::Abs([Convert]::ToInt64($_.handler, 16) - $fa) } | Select-Object -First 1
  if (-not $near) { continue }
  $cls = $near.name
  $dist = [Convert]::ToInt64($g.Name, 16) - [Convert]::ToInt64($near.handler, 16)
  $v = [int]$votes[$cls]
  $top = @($votes.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 1)
  $agree = if (-not $top.Count) { 'start.mps does not use the class' } elseif ($top[0].Key -eq $cls) { "start.mps uses $v of its $($g.Count) members on $cls objects" } else { "start.mps uses $($top[0].Value) of them on $($top[0].Key), $v on $cls" }
  $ev = "nearest factory: $cls at $($near.handler) ($('{0:+0;-0}' -f $dist) bytes); $agree"
  if ($top.Count -and $top[0].Key -ne $cls -and $top[0].Value -ge 3) {
    # strong script evidence beats address order (RKbdInp/RSelList are not laid out factory-then-members)
    $ev = "start.mps uses $($top[0].Value) of its $($g.Count) members on $($top[0].Key) objects and $v on $cls (the nearest factory, $('{0:+0;-0}' -f $dist) bytes)"
    $cls = $top[0].Key
  }
  $owners[$g.Name] = $cls
  $plan.Add("$($g.Name)`t$cls`tregisterScriptMembers`tregisters $(@($g.Group | ForEach-Object name) -join ', '); $ev")
  foreach ($r in $g.Group) {
    if ($r.kind -eq 'method' -and $r.handler) { $plan.Add("$($r.handler)`t$cls`tplay_$($r.name)`tmethod $($r.name) registered by $($g.Name); $ev") }
    if ($r.kind -eq 'property' -and $r.setter) { $plan.Add("$($r.setter)`t$cls`tset_$($r.name)`tsetter of property $($r.name) registered by $($g.Name); $ev") }
    if ($r.kind -eq 'property' -and $r.getter) { $plan.Add("$($r.getter)`t$cls`tget_$($r.name)`tgetter of property $($r.name) registered by $($g.Name); $ev") }
  }
}
foreach ($r in $regs | Where-Object kind -eq 'class') {
  if ($r.handler) { $plan.Add("$($r.handler)`t$($r.name)`tfactory`tfactory passed to OMSR(`"$($r.name)`") in $($r.fn)") }
}
foreach ($r in $regs | Where-Object kind -eq 'command') {
  if ($r.handler) { $plan.Add("$($r.handler)`tCommand`t$($r.name)`thandler of script command $($r.name) (YExtend in $($r.fn))") }
}
# an empty function (just `return;`) serving as several handlers is named doNothing
$empty = @{}
foreach ($m in [regex]::Matches($text, '(?m)^// ---- \S+ @ ([0-9a-f]{8})\r?\n(?:\r?\n/\*(?:(?!\*/)[\s\S])*\*/\r?\n)?\r?\n[^\n{]*\([^\n]*\)\r?\n\r?\n\{\r?\n  return;\r?\n\}')) { $empty[$m.Groups[1].Value] = 1 }
$plan = [System.Collections.Generic.List[string]](@($plan | ForEach-Object { $q = $_ -split "`t"; if ($empty.ContainsKey($q[0])) { "$($q[0])`t$($q[1])`tdoNothing`tempty function; $($q[3])" } else { $_ } }))
# one function, one name: keep the first claim, report the others
$seen = @{}; $final = [System.Collections.Generic.List[string]]::new(); $final.Add($plan[0]); $dups = 0
foreach ($l in $plan | Select-Object -Skip 1) { $a = ($l -split "`t")[0]; if ($seen.ContainsKey($a)) { $dups++; continue }; $seen[$a] = 1; $final.Add($l) }
[IO.File]::WriteAllLines((Join-Path $outDir "$Binary.names.plan.tsv"), $final)
$k = $regs | Group-Object kind | ForEach-Object { "$($_.Name) $($_.Count)" }
"registrations: $($regs.Count) ($($k -join ', ')); member functions owned: $($owners.Count) of $(@($regs | Where-Object { $_.kind -in 'method','property','flag' } | Group-Object fn).Count); plan rows: $($final.Count - 1) (dropped $dups second claims)"
"no name read: $(@($regs | Where-Object { -not $_.name }).Count); handlers missing: $(@($regs | Where-Object { $_.kind -in 'method','command','class' -and -not $_.handler }).Count)"





