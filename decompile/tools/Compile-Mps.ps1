<#
  Compile trinkets script source (.mps text, e.g. extracted\mps\*.src.mps) to the compiled form the game ships.
  Usage:
    .\Compile-Mps.ps1 -Source ..\extracted\mps\STARTUP.src.mps -Output ..\out\STARTUP.MPS
    .\Compile-Mps.ps1 -Source ..\extracted\mps -OutDir ..\out          # every *.src.mps in a folder
  Source text is read as Latin-1 (the decompiler writes it that way; bytes map 1:1 to the game's Mac Roman).
  To use a compiled script in the game, put it where the game loads scripts from (the CD's scripts\ folder,
  or a copy of it) under the original file name.
#>
param(
  [Parameter(Mandatory)] [string] $Source,
  [string] $Output,
  [string] $OutDir
)
$ErrorActionPreference = 'Stop'
if (-not ('Cf4.MpsCompiler' -as [type])) {
  Add-Type -Path (Join-Path $PSScriptRoot 'MpsTool.cs'), (Join-Path $PSScriptRoot 'MpsCompiler.cs')
}
$Source = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Source)
if (Test-Path $Source -PathType Container) {
  if (-not $OutDir) { throw '-OutDir is required when -Source is a folder' }
  $OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
  $items = Get-ChildItem $Source -File -Filter *.src.mps | ForEach-Object {
    [pscustomobject]@{ In = $_.FullName; Out = Join-Path $OutDir (($_.Name -replace '\.src\.mps$', '') + '.mps') }
  }
} else {
  if (-not $Output) {
    $base = [IO.Path]::GetFileName($Source) -replace '\.src\.mps$', '' -replace '\.mps$', ''
    $Output = Join-Path ($(if ($OutDir) { $OutDir } else { Split-Path $Source })) ($base + '.compiled.mps')
  }
  $items = @([pscustomobject]@{ In = $Source; Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output) })
}
foreach ($it in $items) {
  New-Item -ItemType Directory -Force (Split-Path $it.Out) | Out-Null
  try {
    $bytes = [Cf4.MpsCompiler]::CompileFile($it.In)
    [IO.File]::WriteAllBytes($it.Out, $bytes)
    $s = [Cf4.MpsScript]::Load($it.Out)
    [pscustomobject]@{ Source = Split-Path $it.In -Leaf; Output = $it.Out; Instr = $s.Code.Count; Symbols = $s.SymbolCount; Bytes = $bytes.Length; Status = 'ok' }
  } catch {
    $msg = if ($_.Exception.InnerException) { $_.Exception.InnerException.Message } else { $_.Exception.Message }
    [pscustomobject]@{ Source = Split-Path $it.In -Leaf; Output = ''; Status = "ERROR $msg" }
  }
}
