# headless_import.ps1 - import assets into MegaJam2026 without opening the editor.
# Usage: powershell -File headless_import.ps1 -What audio -Only "A_Gravel_Loop,A_Gravel_Loop_2"
#   -What : MJ_WHAT for import_assets.py (map,audio,meshes; comma list)
#   -Only : MJ_ONLY (comma list of asset base names; empty = all)
# The editor must be closed (the project files would be locked).
param(
  [string]$What = "audio",
  [string]$Only = "",
  [string]$Script = ""
)
$ErrorActionPreference = "Stop"
$repo = "C:\MarsLFG"
$uproject = Join-Path $repo "Project\MegaJam2026.uproject"
$cmd = "C:\Program Files\Epic Games\UE_5.9\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
if (-not $Script) { $Script = Join-Path $repo "Project\Outils\import_assets.py" }
if (Get-Process UnrealEditor -ErrorAction SilentlyContinue) { Write-Error "Unreal Editor is open; close it first." }
$env:MJ_WHAT = $What
$env:MJ_ONLY = $Only
$log = Join-Path $env:TEMP ("headless_import_" + (Get-Date -Format "yyyyMMdd_HHmmss") + ".log")
$argList = @("`"$uproject`"", "-run=pythonscript", "-script=`"$Script`"", "-unattended", "-nosplash", "-nullrhi", "-nop4", "-stdout", "-FullStdOutLogOutput")
$p = Start-Process -FilePath $cmd -ArgumentList $argList -NoNewWindow -Wait -PassThru -RedirectStandardOutput $log
Write-Output "exit=$($p.ExitCode) log=$log"
Select-String -Path $log -Pattern "\[MJ import\]|LogPythonScriptCommandlet|Error:" | Select-Object -Last 40 | ForEach-Object { $_.Line }
exit $p.ExitCode


