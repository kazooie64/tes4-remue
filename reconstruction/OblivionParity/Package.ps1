param([string]$LogName = 'package.log', [string]$ArchiveDir = (Join-Path $PSScriptRoot '..\Packaged'))
$ProjectDir = $PSScriptRoot
$Engine = 'C:\Users\Owner\Epic Games\UE_5.9'
& "$Engine\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun "-project=$ProjectDir\OblivionParity.uproject" -nop4 -platform=Win64 -clientconfig=Development -build -cook -map=/Engine/Maps/Entry -stage -pak -archive "-archivedirectory=$ArchiveDir" "-ubtargs=-NoUBA" -unattended -utf8output *> "$ProjectDir\..\$LogName"
exit $LASTEXITCODE
