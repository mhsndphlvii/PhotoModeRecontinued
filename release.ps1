# Builds, tests and packages the version in version.h.
#   .\release.ps1 -Check   a trial, into native-build\candidate; works with uncommitted changes
#   .\release.ps1          the release, into dist\<version>, with a git tag; pushes nothing
# -SkipLinux leaves the PengVIn package out.
param([switch]$Check, [switch]$SkipLinux)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
Set-Location $root

if (-not $env:VISE) { $env:VISE = "$env:TEMP\opencode\photo-vise" }
if (-not $env:GAME) { $env:GAME = 'D:\scarlett\game_scarlett_master.exe' }
if (-not (Test-Path "$env:VISE\sdk\include\vise.h")) { throw 'Set VISE to a VISE source checkout' }
if (-not (Test-Path $env:GAME)) { throw 'Set GAME to game_scarlett_master.exe, build 1.0.2.1' }
if ([IO.File]::ReadAllText("$root\version.h") -notmatch '#define PME_VERSION "(\d+\.\d+\.\d+(?:-beta\.\d+)?)"') { throw 'No version in version.h' }
$version = $Matches[1]
$final = "$root\dist\$version"

if (-not $Check) {
    if (git status --porcelain) { throw 'Commit your changes first' }
    if ((git rev-parse --abbrev-ref HEAD) -ne 'main') { throw 'Releases are made from main' }
    if (git tag --list "v$version") { throw "v$version is already tagged. Run set-version.ps1 first" }
    if (Test-Path $final) { throw "dist\$version already exists. Run set-version.ps1 first" }
    $changes = [IO.File]::ReadAllText("$root\CHANGELOG.md")
    if ($changes -notmatch "(?m)^## $([regex]::Escape($version)) - \d{4}-\d\d-\d\d\s+- \S") { throw "Describe $version in CHANGELOG.md first" }
}

# Everything is made here first, so a failed build leaves nothing in dist.
$stage = "$root\native-build\candidate"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory $stage | Out-Null

function ConvertTo-WslPath($path) { '/mnt/' + $path.Substring(0, 1).ToLower() + $path.Substring(2).Replace('\', '/') }

$linux = $null
$linuxGame = "$root\native-build\linux-game.exe"
$linuxLog = "$root\native-build\linux-build.log"
try {
    if (-not $SkipLinux) {
        Copy-Item $env:GAME $linuxGame -Force      # WSL may not see the game's own drive
        $arguments = @('--cd', "`"$root`"", '--', 'env',
            "`"GAME=$(ConvertTo-WslPath $linuxGame)`"", "`"VISE=$(ConvertTo-WslPath $env:VISE)`"",
            "`"PACKAGE=$(ConvertTo-WslPath "$stage\PhotoModeExtended-PengVIn-$version.tar.gz")`"",
            'bash', 'linux/build.sh')
        $linux = Start-Process wsl.exe $arguments -PassThru -NoNewWindow -RedirectStandardOutput $linuxLog -RedirectStandardError "$linuxLog.err"
        $null = $linux.Handle                     # keeps ExitCode readable
        # The tests measure real time: side by side only where there are cores to spare.
        if ([Environment]::ProcessorCount -lt 16) { $linux.WaitForExit() }
    }
    & cmd.exe /c "`"$root\build-native.cmd`""
    $windowsCode = $LASTEXITCODE
    if ($linux) {
        $linux.WaitForExit()
        Get-Content $linuxLog, "$linuxLog.err"
        if ($linux.ExitCode -ne 0) { throw 'The Linux build or its tests failed' }
    }
    if ($windowsCode -ne 0) { throw 'The Windows build or its tests failed' }
} finally {
    if ($linux -and -not $linux.HasExited) { $linux.WaitForExit() }
    if (Test-Path $linuxGame) { Remove-Item $linuxGame -Force }
}

Compress-Archive -Path "$root\native-package\*" -DestinationPath "$stage\PhotoModeExtended-Native-$version.zip"
$sums = Get-ChildItem $stage -File | Sort-Object Name | ForEach-Object { "$((Get-FileHash $_.FullName).Hash.ToLower())  $($_.Name)" }
[IO.File]::WriteAllText("$stage\SHA256SUMS.txt", ($sums -join "`n") + "`n")

if ($Check) { "`nTrial $version is in native-build\candidate"; $sums; return }

New-Item -ItemType Directory "$root\dist" -Force | Out-Null
Move-Item $stage $final
git tag -a "v$version" -m "Photo Mode Extended $version"
if ($LASTEXITCODE -ne 0) { throw "dist\$version is ready, but the git tag failed" }
"`nReleased $version in dist\$version, tagged v$version. Nothing was pushed."
$sums
