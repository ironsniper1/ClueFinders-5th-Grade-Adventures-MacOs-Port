<#
  Decode the NFNT bitmap fonts (font.rsc) into specimen sheets, glyph atlases and metrics.
  Output: extracted\fonts\font<id>_specimen.png, font<id>_atlas.png, font<id>.json, fonts.txt
  Usage: .\Convert-Nfnt.ps1 [-SwapStrike]   (-SwapStrike byte-swaps the 1-bpp strike words; see notes)
#>
param(
  [string] $Root = (Split-Path $PSScriptRoot -Parent),
  [switch] $SwapStrike
)
$ErrorActionPreference = 'Stop'
if (-not ('Cf4.Nfnt' -as [type])) { Add-Type -Path (Join-Path $PSScriptRoot 'NfntTool.cs') -ReferencedAssemblies System.Drawing }
$out = Join-Path $Root 'extracted\fonts'
New-Item -ItemType Directory -Force $out | Out-Null
$report = foreach ($f in Get-ChildItem (Join-Path $Root 'extracted\rsc') -Recurse -File -Filter *.bin | Where-Object { $_.Directory.Name -eq 'NFNT' }) {
  $n = [Cf4.Nfnt]::Load([IO.File]::ReadAllBytes($f.FullName), [bool]$SwapStrike)
  $name = 'font' + $f.BaseName
  [Cf4.NfntExport]::Specimen($n, "$($f.Directory.Parent.Name) NFNT $($f.BaseName)", (Join-Path $out "${name}_specimen.png"))
  [Cf4.NfntExport]::Atlas($n, (Join-Path $out "${name}_atlas.png"), (Join-Path $out "$name.json"))
  "{0,-6} {1}" -f $f.BaseName, $n.Describe()
}
$report | Set-Content -Encoding utf8 (Join-Path $out 'fonts.txt')
$report
