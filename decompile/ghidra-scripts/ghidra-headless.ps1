# Runs Ghidra headless. Set GHIDRA_HOME to the Ghidra folder (12.2 was used) and JAVA_HOME to a JDK (25 was used).
# Usage: .\ghidra-headless.ps1 <analyzeHeadless args...>
if (-not $env:GHIDRA_HOME) { throw 'Set GHIDRA_HOME to your Ghidra folder.' }
if ($env:JAVA_HOME) { $env:PATH = "$env:JAVA_HOME\bin;$env:PATH" }
& "$env:GHIDRA_HOME\support\analyzeHeadless.bat" @args
exit $LASTEXITCODE
