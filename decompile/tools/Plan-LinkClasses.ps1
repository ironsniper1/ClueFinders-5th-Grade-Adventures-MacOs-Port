# Names the game's callback-link template classes OMLinkToObj<T>, after 4th Grade's Borland RTTI, which has one
# OMLinkToObj<T> (5 vtable slots, base OMLink) per class T next to OMLinkToFct. The engine DLLs of 5th Grade
# have only OMLink and OMLinkToFct: the templates are compiled into the game.
# A 5-slot unnamed class qualifies when it behaves as a link:
#   - copy: one of its methods allocates (operator_new) and stores its own vtable in the copy, and
#   - execute: vtable slot 0 or 1 (read from the exe; identical code is shared between instantiations) calls through a function pointer held in a field,
# and every call of its constructor passes an object of one class T (the caller's typed `this`, or a cast).
# Output: notes\classes\link_classes.plan.tsv (old, new, evidence)
param([string]$Root = (Split-Path $PSScriptRoot -Parent))
$ErrorActionPreference = 'Stop'
$src = [IO.File]::ReadAllText((Join-Path $Root 'output\5THAD32.EXE\5THAD32.EXE.c'))
$ren = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\engine_match\classes.plan.tsv') -Delimiter "`t") { $ren[$r.old] = $r.new }
$cands = @(Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t" | Where-Object { -not $ren[$_.name] -and $_.name -like 'Class_*' -and $_.slots -eq '5' })
$funcs = foreach ($m in [regex]::Matches($src, '(?ms)^// ---- (\S+) @ ([0-9a-f]{8})(?!  \(thunk\))\r?\n(.*?)(?=^// ---- )')) {
  $body = $m.Groups[3].Value
  $nocm = [regex]::Replace($body, '(?s)/\*.*?\*/', '')   # the plate mentions Class::name too
  $sig = [regex]::Match($nocm, '(?m)^(?!//)[^\n{]*?\b(?:(\w+)::)?(~?\w+)\s*\(\s*(?:(\w+) \*this)?')
  $code = $body.Substring([Math]::Max(0, $body.IndexOf('{')))
  [pscustomobject]@{ at = $m.Groups[2].Value; ns = $sig.Groups[1].Value; thisT = ($sig.Groups[3].Value -replace '^void$', ''); code = $code }   # void *this tells nothing
}
# vtable slots straight from the exe (slots 0 and 1 are execute(void *) / execute() in OMLinkToFct)
$exe = Get-ChildItem -Path (Split-Path $Root -Parent) -Recurse -Filter 5THAD32.EXE | Where-Object { $_.FullName -notmatch '\\(decomp)\\' } | Select-Object -First 1
$img = [IO.File]::ReadAllBytes($exe.FullName)
$pe = [BitConverter]::ToInt32($img, 0x3c); $nsec = [BitConverter]::ToUInt16($img, $pe + 6); $opt = [BitConverter]::ToUInt16($img, $pe + 20); $ib = [BitConverter]::ToUInt32($img, $pe + 52)
$secs = for ($i = 0; $i -lt $nsec; $i++) { $o = $pe + 24 + $opt + 40 * $i; [pscustomobject]@{ va = [BitConverter]::ToUInt32($img, $o + 12); vs = [BitConverter]::ToUInt32($img, $o + 8); raw = [BitConverter]::ToUInt32($img, $o + 20) } }
function Read-Dword([uint32]$va) { $rva = $va - $ib; foreach ($sc in $secs) { if ($rva -ge $sc.va -and $rva -lt $sc.va + $sc.vs) { return [BitConverter]::ToUInt32($img, [int]($rva - $sc.va + $sc.raw)) } }; $null }
$byAddr = @{}; foreach ($fx in $funcs) { $byAddr[$fx.at] = $fx }
$thunk = @{}; foreach ($t in [regex]::Matches($src, '(?m)^// ---- \S+ @ ([0-9a-f]{8})  \(thunk\)\r?\n\r?\n/\* thunk: jumps to \S+ @ ([0-9a-f]{8})')) { $thunk[$t.Groups[1].Value] = $t.Groups[2].Value }
function Get-SlotCode([string]$vt, [int]$slot) { $p = Read-Dword ([Convert]::ToUInt32($vt, 16) + 4 * $slot); if ($null -eq $p) { return '' }; $a = '{0:x8}' -f $p; if ($thunk[$a]) { $a = $thunk[$a] }; if ($byAddr[$a]) { $byAddr[$a].code } else { '' } }
$out = [System.Collections.Generic.List[string]]::new(); $out.Add("old`tnew`tevidence")
$cf4Links = @{}; foreach ($l in Get-Content (Join-Path $Root 'notes\ref_cf4\cf4_rtti_classes.txt')) { if ($l -match '^OMLinkToObj<(\w+)>') { $cf4Links[$Matches[1]] = 1 } }
$baseOf = @{}; foreach ($r in Import-Csv (Join-Path $Root 'notes\classes\classes.tsv') -Delimiter "`t") { $n = if ($ren[$r.name]) { $ren[$r.name] } else { $r.name }; $b = if ($ren[$r.base]) { $ren[$r.base] } else { $r.base }; if ($b) { $baseOf[$n] = $b } }
function Test-Derives([string]$c, [string]$b) { $seen = 0; while ($baseOf[$c] -and $seen -lt 20) { $c = $baseOf[$c]; if ($c -eq $b) { return $true }; $seen++ }; $false }
$report = foreach ($cand in $cands) {
  $cn = $cand.name
  $own = @($funcs | Where-Object { $_.ns -eq $cn })
  $copy = @($own | Where-Object { $_.code -match 'operator_new\(' -and $_.code -match "= &vtable_$cn;" }).Count
  $exec = @(0, 1 | Where-Object { (Get-SlotCode $cand.vtable $_) -match '\(\*\(code \*\)\(?this->field_0x\w+\)?\)\(|\(\*this->field_0x\w+\)\(|\(\*\*\(code \*\*\)\(\(int\)this \+ 0x\w+\)\)\(' }).Count
  $rx = [regex]("\b$cn::ctor_or_dtor\s*\(\s*&?\w+,\s*(\(\w+ \*\))?(\w+)")
  $objs = @(foreach ($fx in $funcs) {
    foreach ($hit in $rx.Matches($fx.code)) {
      $arg = $hit.Groups[2].Value
      if ($hit.Groups[1].Value) { $hit.Groups[1].Value -replace '[()* ]', '' }
      elseif ($arg -eq 'this' -and $fx.thisT) { $fx.thisT }
      else { "?$arg" }
    }
    # built in place: local.vtable = (X_vtbl *)&vtable_X; ... local.field_0x8 = (int)obj;
    foreach ($inl in [regex]::Matches($fx.code, "(\w+)\.vtable = \($cn" + '_vtbl \*\)&vtable_' + "$cn;")) {
      $st = [regex]::Match($fx.code, [regex]::Escape($inl.Groups[1].Value) + '\.field_0x8 = (?:\((?:int|\w+ \*)\))?(\w+);')
      if (-not $st.Success) { continue }
      $arg = $st.Groups[1].Value
      if ($arg -eq 'this' -and $fx.thisT) { $fx.thisT } else { "?$arg" }
    }
    # built in split stack locals: local_28 = &vtable_X; ... local_20 = obj;  (the object field is 8 bytes above the vtable)
    foreach ($inl in [regex]::Matches($fx.code, "(?m)^\s*(?:local_|\w*Stack_)([0-9a-f]+) = &vtable_$cn;")) {
      $ob = '(?:local_|\w*Stack_){0:x}' -f ([Convert]::ToInt32($inl.Groups[1].Value, 16) - 8)
      $st = [regex]::Match($fx.code, "(?m)^\s*$ob = (?:\((?:int|\w+ \*)\))?(\w+);")
      if (-not $st.Success) { continue }
      $arg = $st.Groups[1].Value
      $decl = [regex]::Match($fx.code, "(?m)^\s+(\w+) \*$arg;")
      if ($arg -eq 'this' -and $fx.thisT) { $fx.thisT } elseif ($arg -ne 'this' -and $decl.Success -and $decl.Groups[1].Value -notmatch '^(undefined\d*|void|int|uint|char|byte|code)$') { $decl.Groups[1].Value } else { "?$arg" }
    }
  })
  $kinds = @($objs | Select-Object -Unique)
  $tcls = if ($kinds.Count -eq 1 -and $kinds[0] -notmatch '^\?' -and $kinds[0] -notlike 'Class_*') { $kinds[0] } else { $null }
  if ($copy -and $exec -and $tcls) {
    $out.Add("$cn`tOMLinkToObj<$tcls>`t4th Grade RTTI pattern OMLinkToObj<T> (5 slots, base OMLink); link shape here (copy + call through a stored function pointer); all $($objs.Count) constructions (constructor calls or in-place builds) store a $tcls as the object")
  }
  elseif ($copy -and $exec) {
    # rule 2: the typed objects (untyped ones ignored) are all T or subclasses of T, at least two are exactly T,
    # and 4th Grade has OMLinkToObj<T> too
    $typed = @($objs | Where-Object { $_ -notmatch '^\?' -and $_ -notlike 'Class_*' })
    $exact = @($typed | Group-Object | Sort-Object Count -Descending)
    foreach ($g in $exact) {
      $t = $g.Name
      if ($g.Count -lt 2 -or -not $cf4Links[$t]) { continue }
      $bad = @($typed | Where-Object { $_ -ne $t -and -not (Test-Derives $_ $t) })
      if ($bad.Count) { continue }
      $tcls = $t
      $out.Add("$cn`tOMLinkToObj<$t>`t4th Grade RTTI has OMLinkToObj<$t>; link shape here (copy + call through a stored function pointer); of $($objs.Count) constructions, $($g.Count) store a $t and $($typed.Count - $g.Count) a $t subclass ($(@($objs | Where-Object { $_ -match '^\?' }).Count) untyped)")
      break
    }
  }
  [pscustomobject]@{ cls = $cn; size = $cand.size; copy = $copy; exec = $exec; T = $tcls; objs = (($objs | Group-Object | Sort-Object Count -Descending | ForEach-Object { "$($_.Name) x$($_.Count)" }) -join ', ') }
}
# a T found for more than one link class is ambiguous (one may be built for a subclass in an inherited method): none of them is named
$dupT = @($report | Where-Object T | Group-Object T | Where-Object Count -gt 1 | ForEach-Object Name)
# a T that already has a named OMLinkToObj<T> is ambiguous too
$dupT += @($report | Where-Object { $_.T -and $ren.Values -contains "OMLinkToObj<$($_.T)>" } | ForEach-Object T)
$out = [System.Collections.Generic.List[string]]($out | Where-Object { $_ -notmatch "`tOMLinkToObj<(?:$(($dupT | ForEach-Object { [regex]::Escape($_) }) -join '|'))>`t" -or -not $dupT.Count })
"ambiguous (more than one link class): $($dupT -join ', ')"
[IO.File]::WriteAllLines((Join-Path $Root 'notes\classes\link_classes.plan.tsv'), $out)
$report | Sort-Object T, cls | Format-Table -AutoSize | Out-String -Width 250
"planned: $($out.Count - 1) of $($cands.Count) unnamed 5-slot classes"
