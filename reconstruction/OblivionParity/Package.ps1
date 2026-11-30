param(
    [string]$LogName = 'package.log',
    [string]$ArchiveDir,
    [ValidateSet('Development', 'Shipping')]
    [string]$Configuration = 'Development',
    [switch]$ReportOnly
)
$ErrorActionPreference = 'Stop'
$arguments = @('-B', (Join-Path $PSScriptRoot 'Tools\build_slot.py'),
               '--configuration', $Configuration, '--log-name', $LogName)
if ($ArchiveDir) { $arguments += @('--archive-dir', $ArchiveDir) }
if ($ReportOnly) { $arguments += '--report-only' }
& python @arguments
exit $LASTEXITCODE
