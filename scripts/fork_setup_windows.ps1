# Sets up a Windows PC to build this fork (veid71/OrcaSlicer, branch qidi-features) locally.
#
# Run it in PowerShell:
#   irm https://raw.githubusercontent.com/veid71/OrcaSlicer/qidi-features/scripts/fork_setup_windows.ps1 | iex
#
# It installs Git, CMake, Perl and the Visual Studio 2022 C++ build tools with WinGet (Windows asks to allow the
# Visual Studio install), clones the fork into C:\OrcaSlicer, or updates it if it is already there, and then builds
# the dependencies and OrcaSlicer. The first build takes 1-2 hours; later builds only recompile what changed.
# Running it again is safe: Visual Studio is not reinstalled and an existing clone is updated.
#
# Set $env:ORCA_DIR before running to use another folder, and $env:ORCA_SKIP_BUILD=1 to install and clone only.

$ErrorActionPreference = 'Stop'
$repo   = 'https://github.com/veid71/OrcaSlicer.git'
$branch = 'qidi-features'
$dir    = if ($env:ORCA_DIR) { $env:ORCA_DIR } else { 'C:\OrcaSlicer' }

function Update-PathFromRegistry {
    # WinGet installs add to the stored PATH, which this already running window does not see.
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User')
}

function Invoke-Step([string]$what, [scriptblock]$action) {
    Write-Host ''
    Write-Host "==> $what" -ForegroundColor Cyan
    & $action
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)." }
}

if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    throw 'WinGet was not found. Install "App Installer" from the Microsoft Store, then run this again.'
}

if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Invoke-Step 'Installing Git' {
        winget install -e --source=winget --id=Git.Git --accept-package-agreements --accept-source-agreements
    }
    Update-PathFromRegistry
}

if (Test-Path (Join-Path $dir '.git')) {
    $current = "$(git -C $dir rev-parse --abbrev-ref HEAD)".Trim()
    if (-not $current) { throw "$dir is not a usable Git checkout. Delete or rename the folder and run this again." }
    if ($current -ne $branch) { throw "$dir has the branch '$current' checked out, not '$branch'. Switch to '$branch' and run this again." }
    git -C $dir pull --ff-only origin $branch
    if ($LASTEXITCODE -ne 0) {
        throw "Could not update $dir from GitHub: it has local changes or commits that GitHub doesn't have. Commit or stash them (or ask Claude to), then run this again."
    }
} else {
    Invoke-Step "Cloning the fork into $dir" {
        git clone --branch $branch --single-branch --filter=blob:none $repo $dir
    }
}

$buildScript = Join-Path $dir 'build_win.bat'

# build_win.bat always reinstalls Visual Studio when asked to, so only ask when Visual Studio 2022 with the C++ tools
# isn't there yet.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$haveVs  = (Test-Path $vswhere) -and
           (& $vswhere -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.Windows11SDK.22621 -property installationPath)
if ($haveVs) {
    Invoke-Step 'Installing CMake and Perl (Visual Studio 2022 is already installed)' { cmd /c "`"$buildScript`" -u" }
} else {
    Invoke-Step 'Installing CMake, Perl and the Visual Studio 2022 C++ build tools' {
        cmd /c "`"$buildScript`" -u --install-vs buildtools --vs 2022"
    }
}
Update-PathFromRegistry

if ($env:ORCA_SKIP_BUILD -eq '1') {
    Write-Host ''
    Write-Host "Tools installed and the fork is in $dir. Skipped the build (ORCA_SKIP_BUILD=1)." -ForegroundColor Green
    return
}

Invoke-Step 'Building the dependencies and OrcaSlicer (the first time takes 1-2 hours)' {
    cmd /c "`"$buildScript`" -d -s -i --vs 2022"
}

Write-Host ''
Write-Host "Done. Start OrcaSlicer from $dir\build\OrcaSlicer\orca-slicer.exe" -ForegroundColor Green
Write-Host 'Next: in the Claude desktop app, open Settings > Claude Code > Remote Control and add this folder:' -ForegroundColor Green
Write-Host "  $dir" -ForegroundColor Green
