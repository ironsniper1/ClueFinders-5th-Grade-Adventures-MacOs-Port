<#
  Round-trip test: original compiled .mps -> decompile -> compile -> compare with the original.
  Comparison ignores only fields the Mac compiler left uninitialised (see MpsCompare.cs).
  Usage: .\Test-MpsRoundTrip.ps1 [-Scripts ..\..\scripts] [-Detail 8]
#>
param(
  [string] $Scripts = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'scripts'),
  [int] $Detail = 6
)
$ErrorActionPreference = 'Stop'
if (-not ('Cf4.MpsCompiler' -as [type])) {
  Add-Type -Path (Join-Path $PSScriptRoot 'MpsTool.cs'), (Join-Path $PSScriptRoot 'MpsCompiler.cs'), (Join-Path $PSScriptRoot 'MpsCompare.cs')
}
$tmp = Join-Path ([IO.Path]::GetTempPath()) 'cf4-mps-roundtrip'
New-Item -ItemType Directory -Force $tmp | Out-Null
$pass = 0; $fail = 0
foreach ($f in Get-ChildItem $Scripts -File -Filter *.mps) {
  $orig = [Cf4.MpsScript]::Load($f.FullName)
  $src = (New-Object Cf4.MpsDecompiler $orig).Run()
  $srcPath = Join-Path $tmp ($f.BaseName + '.src.mps')
  [IO.File]::WriteAllText($srcPath, $src, [Cf4.MpsScript]::TextEncoding)
  try {
    $bytes = [Cf4.MpsCompiler]::CompileFile($srcPath)
  } catch {
    $fail++; "{0,-12} COMPILE ERROR: {1}" -f $f.Name, $_.Exception.InnerException.Message; continue
  }
  $outPath = Join-Path $tmp ($f.BaseName + '.mps')
  [IO.File]::WriteAllBytes($outPath, $bytes)
  $re = [Cf4.MpsScript]::Load($outPath)
  $d = [Cf4.MpsCompare]::Diff($orig, $re, $Detail)
  $rawSame = [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes($f.FullName), [byte[]]$bytes)
  if ($d.Count -eq 0) { $pass++; "{0,-12} OK{1}" -f $f.Name, $(if ($rawSame) { '  (byte-identical)' } else { '' }) }
  else { $fail++; "{0,-12} DIFF" -f $f.Name; $d | ForEach-Object { "      $_" } }
}
"passed $pass / $($pass + $fail)"
