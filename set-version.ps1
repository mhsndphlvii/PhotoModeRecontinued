# Starts a new version: .\set-version.ps1 1.0.0 or 1.0.0-beta.2
param([Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+(-beta\.\d+)?$')][string]$Version)
$ErrorActionPreference = 'Stop'
$utf8 = New-Object Text.UTF8Encoding $false
$header = Join-Path $PSScriptRoot 'version.h'
$log = Join-Path $PSScriptRoot 'CHANGELOG.md'
$text = [IO.File]::ReadAllText($header)
if ($text -notmatch '#define PME_VERSION "(\d+\.\d+\.\d+(?:-beta\.\d+)?)"') { throw 'No version in version.h' }
$old = $Matches[1]
# As four numbers; a beta comes before the version it is for.
function ConvertTo-Order([string]$v) { $base, $beta = $v -split '-beta\.'; if (-not $beta) { $beta = 65000 }; [version]"$base.$beta" }
if ((ConvertTo-Order $Version) -le (ConvertTo-Order $old)) { throw "$Version is not newer than $old" }
$changes = [IO.File]::ReadAllText($log)
$first = $changes.IndexOf('## ')
if ($first -lt 0) { throw 'No version section in CHANGELOG.md' }
$section = "## $Version - $(Get-Date -Format 'yyyy-MM-dd')`n`n- `n`n"
if ($changes.Contains("`r`n")) { $section = $section.Replace("`n", "`r`n") }
[IO.File]::WriteAllText($log, $changes.Insert($first, $section), $utf8)
[IO.File]::WriteAllText($header, $text.Replace("`"$old`"", "`"$Version`""), $utf8)
"$old -> $Version. Now describe the changes in CHANGELOG.md."
