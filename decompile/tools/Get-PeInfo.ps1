# Read-only PE summary: machine, build time, linker version, sections, imported DLLs (with counts),
# exports, version-resource strings, and which of the given words occur as strings in the file.
# Usage: .\Get-PeInfo.ps1 <file> [-Words a,b,c]
param([Parameter(Mandatory)][string]$Path, [string[]]$Words = @())
$ErrorActionPreference = 'Stop'
$b = [IO.File]::ReadAllBytes((Resolve-Path $Path).Path)
function U16($o) { [BitConverter]::ToUInt16($b, $o) }
function U32($o) { [BitConverter]::ToUInt32($b, $o) }
$pe = U32 0x3c
$nsec = U16 ($pe + 6); $time = [DateTimeOffset]::FromUnixTimeSeconds((U32 ($pe + 8))).UtcDateTime
$opt = $pe + 24; $optSize = U16 ($pe + 20)
$link = '{0}.{1:d2}' -f $b[$opt + 2], $b[$opt + 3]
$base = U32 ($opt + 28)
$secs = @()
for ($i = 0; $i -lt $nsec; $i++) {
  $s = $opt + $optSize + 40 * $i
  $secs += [pscustomobject]@{ name = ([Text.Encoding]::ASCII.GetString($b, $s, 8)).TrimEnd([char]0); va = U32 ($s + 12); vsize = U32 ($s + 8); raw = U32 ($s + 20); rsize = U32 ($s + 16) }
}
function Off($rva) { foreach ($s in $secs) { if ($rva -ge $s.va -and $rva -lt $s.va + [Math]::Max($s.vsize, $s.rsize)) { return [int]($rva - $s.va + $s.raw) } }; -1 }
function CStr($o) { if ($o -lt 0) { return '' }; $e = $o; while ($e -lt $b.Length -and $b[$e] -ne 0) { $e++ }; [Text.Encoding]::ASCII.GetString($b, $o, $e - $o) }
$dd = $opt + 96
$imports = @()
$io = Off (U32 ($dd + 8))
if ($io -gt 0) {
  for ($d = $io; ; $d += 20) {
    $nameRva = U32 ($d + 12); if ($nameRva -eq 0) { break }
    $thunk = U32 $d; if ($thunk -eq 0) { $thunk = U32 ($d + 16) }
    $n = 0; $fns = @(); $t = Off $thunk
    while ($t -gt 0 -and (U32 $t) -ne 0) { $v = U32 $t; if (($v -band 0x80000000) -eq 0) { $fns += CStr ((Off $v) + 2) } else { $fns += "#$($v -band 0xffff)" }; $n++; $t += 4 }
    $imports += [pscustomobject]@{ dll = CStr (Off $nameRva); count = $n; sample = ($fns | Select-Object -First 6) -join ', ' }
  }
}
$exports = @()
$eo = Off (U32 $dd)
if ($eo -gt 0) {
  $nn = U32 ($eo + 24); $names = Off (U32 ($eo + 32))
  for ($i = 0; $i -lt $nn; $i++) { $exports += CStr (Off (U32 ($names + 4 * $i))) }
}
$ascii = [Text.Encoding]::ASCII.GetString($b)
$uni = [Text.Encoding]::Unicode.GetString($b)
$ver = @()
foreach ($k in 'CompanyName', 'FileDescription', 'FileVersion', 'ProductName', 'LegalCopyright', 'InternalName', 'OriginalFilename') {
  $m = [regex]::Match($uni, [regex]::Escape($k) + '\x00+([^\x00]{1,80})')
  if ($m.Success) { $ver += "$k=$($m.Groups[1].Value)" }
}
$rich = $ascii.IndexOf('Rich') -ge 0 -and $ascii.IndexOf('Rich') -lt $pe
$hits = @($Words | Where-Object { $ascii.Contains([char]0 + $_ + [char]0) -or $ascii.Contains('"' + $_) })
"== $(Split-Path $Path -Leaf)  ($($b.Length) bytes)"
"   built $($time.ToString('yyyy-MM-dd')) · linker $link$(if ($rich) { ' · MSVC Rich header' }) · image base 0x{0:x}" -f $base
"   sections: " + (($secs | ForEach-Object { '{0} {1:x}' -f $_.name, $_.vsize }) -join ', ')
if ($ver) { "   version: " + ($ver -join ' · ') }
"   imports: " + (($imports | ForEach-Object { "$($_.dll)($($_.count))" }) -join ', ')
if ($exports) { "   exports ($($exports.Count)): " + (($exports | Select-Object -First 25) -join ', ') }
if ($Words) { "   strings found: " + ($(if ($hits) { $hits -join ', ' } else { '(none)' })) }
