<#
  Disassemble compiled trinkets scripts (*.mps) to text listings.
  Usage: .\Disassemble-Mps.ps1 -InputPath ..\..\scripts,..\..\INSTALL -OutDir ..\extracted\mps
#>
param(
  [Parameter(Mandatory)] [string[]] $InputPath,
  [Parameter(Mandatory)] [string]   $OutDir
)
$ErrorActionPreference = 'Stop'
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
if (-not ('Cf4.MpsScript' -as [type])) {
  Add-Type -Path (Join-Path $PSScriptRoot 'MpsTool.cs')
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$files = foreach ($p in $InputPath) {
  if (Test-Path $p -PathType Container) { Get-ChildItem $p -File -Filter *.mps } else { Get-Item $p }
}
foreach ($f in $files) {
  try {
    $s = [Cf4.MpsScript]::Load($f.FullName)
    $txt = [Cf4.MpsDump]::Disassemble($s)
    [IO.File]::WriteAllText((Join-Path $OutDir ($f.BaseName + '.asm')), $txt)
    $dec = New-Object Cf4.MpsDecompiler $s
    # Latin-1: maps the scripts' Mac Roman bytes 1:1 so Compile-Mps.ps1 reproduces them exactly
    [IO.File]::WriteAllText((Join-Path $OutDir ($f.BaseName + '.src.mps')), $dec.Run(), [Cf4.MpsScript]::TextEncoding)
    [pscustomobject]@{ Script = $f.Name; Endian = $(if ($s.BigEndian) { 'BE' } else { 'LE' }); Instr = $s.Code.Count; Words = $s.Words.Length; Symbols = $s.SymbolCount; Unstructured = $dec.Unstructured; Status = 'ok' }
  } catch {
    [pscustomobject]@{ Script = $f.Name; Status = $_.Exception.InnerException.Message + $_.Exception.Message }
  }
}
