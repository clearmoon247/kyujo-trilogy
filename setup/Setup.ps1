# SPDX-License-Identifier: GPL-3.0-only
<#
  Pokemon Stadium Trilogy - Windows Setup.

  What it does, in order (each step prints what it is doing; everything is also written to work\logs\setup.log):
    1. Checks the computer (64-bit Windows 10 or 11) and the folder this kit sits in.
    2. Asks for YOUR game files folder (a folder dialog, or drag your folder onto Setup.bat) and identifies your
       Pokemon Stadium ROMs by SHA-1 (.z64, .n64 and .v64 all work; all 3 revisions of Stadium USA are supported).
    3. Checks WSL (Windows Subsystem for Linux) and offers to install WSL or missing build packages automatically.
    4. Copies the standalone source into WSL's fast Linux filesystem and runs build.sh to build KyujoTrilogy.exe
       on THIS computer from your own game files and the pinned upstream decompilations.
    5. Places the finished program in Game\KyujoTrilogy.exe, configures Game\trilogy-default.cfg to find
       your ROMs automatically, creates a "Play Kyujo Trilogy" shortcut, and offers to launch it.

  This kit contains no ROMs, no decompilation files, and no compiled game code. Everything built on your computer
  is for your own personal use only (see NOTICE.md).

  Parameters (all optional):
    -Roms <path>     Folder containing your ROMs (or a single ROM file; its parent folder is used)
    -Target <name>   Platform(s) to build: windows (default), linux, android, switch, or all
    -Distro <name>   Specific WSL distribution name to use (default: auto-detect Debian/Ubuntu)
    -NoLaunch        Do not offer to start the game at the end
    -Rebuild         Discard the previous WSL build folder and rebuild from scratch
    -AllowLongPath   Do not warn/stop when the kit folder path is long

  Plain ASCII only: Windows PowerShell 5.1 reads files without a BOM using the system ANSI code page.
#>
[CmdletBinding()]
param(
    [string]$Roms = '',
    [ValidateSet('windows', 'linux', 'android', 'switch', 'all')]
    [string]$Target = 'windows',
    [string]$Distro = '',
    [switch]$NoLaunch,
    [switch]$Rebuild,
    [switch]$AllowLongPath
)

Set-StrictMode -Version 2
$ErrorActionPreference = 'Stop'

# ---------------------------------------------------------------------------------------------------------------- paths
$Kit       = Split-Path -Parent $PSScriptRoot
$AppDir    = if (Test-Path (Join-Path $Kit 'app\build.sh')) { Join-Path $Kit 'app' } elseif (Test-Path (Join-Path $Kit 'build.sh')) { $Kit } else { '' }
$Work      = Join-Path $Kit 'work'
$Logs      = Join-Path $Work 'logs'
$Game      = Join-Path $Kit 'Game'
$Packages  = Join-Path $Kit 'Packages'
$SetupLog  = Join-Path $Logs 'setup.log'
$BuildLog  = Join-Path $Logs 'build.log'

# Supported ROM SHA-1 hashes in big-endian .z64 byte order
$KnownRoms = @{
    '8bc8d2ff7df25b26bd0c353d2adfe83e4e3a7a87' = @{ Id = 'kyujo0'; Name = 'Pokemon Stadium (Japan)' }
    'ed7bef5a306f88c0a6e96b15e71fee2ef32058f3' = @{ Id = 'kyujo';  Name = 'Pokemon Stadium (USA) [Rev 0]' }
    '488bb6d112427823d77fcecdd9297fd86875263d' = @{ Id = 'kyujo';  Name = 'Pokemon Stadium (USA) [Rev 1]' }
    '0d3b1d740c6ee6da6923550bf24ad827262fd8c0' = @{ Id = 'kyujo';  Name = 'Pokemon Stadium (USA) [Rev 2]' }
    'd8343e69a7dc63b869cf6361d87cde64444281d3' = @{ Id = 'kyujo2'; Name = 'Pokemon Stadium 2 (USA)' }
}

# ---------------------------------------------------------------------------------------------------------------- output
function Say([string]$Text, [string]$Color = '') {
    if ($Color) { Write-Host $Text -ForegroundColor $Color } else { Write-Host $Text }
    try { Add-Content -Path $SetupLog -Value ("{0}  {1}" -f (Get-Date -Format 'HH:mm:ss'), $Text) -Encoding UTF8 } catch { }
}
function Step([string]$Text) { Say ''; Say ('== ' + $Text) 'Cyan' }
function Fail([string]$Text) { throw $Text }

function Quote-Bash([string]$Value) {
    return "'" + ($Value -replace "'", "'""'""'") + "'"
}

function Invoke-Capture([string]$Program, [string[]]$Arguments) {
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $lines = & $Program @Arguments 2>&1 | ForEach-Object { ("$_") -replace "`0", '' }
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $old }
    return [pscustomobject]@{ Code = $code; Lines = @($lines); Text = (@($lines) -join "`n") }
}

function Invoke-Interactive([string]$Program, [string[]]$Arguments) {
    # Use Start-Process so child stdout/stderr go directly to the console (never into PowerShell's return pipeline)
    # and interactive prompts (like sudo) work natively.
    $quoted = ($Arguments | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join ' '
    $p = Start-Process -FilePath $Program -ArgumentList $quoted -NoNewWindow -PassThru
    $null = $p.Handle
    $p.WaitForExit()
    return [int]$p.ExitCode
}

# ---------------------------------------------------------------------------------------------------------------- ROM hashing
function Get-N64RomSha1([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 4) { return '' }
    if ($bytes[0] -eq 0x37 -and $bytes[1] -eq 0x80) {
        # .v64 byte-swapped (16-bit) -> .z64 big-endian
        for ($i = 0; $i -lt $bytes.Length; $i += 2) {
            $t = $bytes[$i]
            $bytes[$i] = $bytes[$i + 1]
            $bytes[$i + 1] = $t
        }
    } elseif ($bytes[0] -eq 0x40 -and $bytes[1] -eq 0x12) {
        # .n64 little-endian (32-bit) -> .z64 big-endian
        for ($i = 0; $i -lt $bytes.Length; $i += 4) {
            $t0 = $bytes[$i]; $t1 = $bytes[$i + 1]
            $bytes[$i] = $bytes[$i + 3]; $bytes[$i + 1] = $bytes[$i + 2]
            $bytes[$i + 2] = $t1; $bytes[$i + 3] = $t0
        }
    } elseif (-not ($bytes[0] -eq 0x80 -and $bytes[1] -eq 0x37)) {
        return ''
    }
    $sha1 = [Security.Cryptography.SHA1]::Create()
    try {
        $hash = $sha1.ComputeHash($bytes)
        return ([BitConverter]::ToString($hash) -replace '-', '').ToLowerInvariant()
    } finally {
        $sha1.Dispose()
    }
}

function Scan-RomFolder([string]$Folder) {
    $found = @{}
    $validSizes = @(16777216L, 33554432L, 67108864L)
    $candidates = @()
    # Scan top folder and up to 2 levels of subfolders (matching build.sh -maxdepth 3)
    $queue = New-Object 'System.Collections.Generic.Queue[object]'
    $queue.Enqueue(@{ Dir = $Folder; Depth = 0 })
    while ($queue.Count -gt 0) {
        $item = $queue.Dequeue()
        try {
            foreach ($f in [IO.Directory]::GetFiles($item.Dir)) {
                $ext = [IO.Path]::GetExtension($f).ToLowerInvariant()
                if (@('.z64', '.n64', '.v64') -contains $ext) {
                    $fi = New-Object IO.FileInfo($f)
                    if ($validSizes -contains $fi.Length) { $candidates += $fi }
                }
            }
            if ($item.Depth -lt 2) {
                foreach ($d in [IO.Directory]::GetDirectories($item.Dir)) {
                    $queue.Enqueue(@{ Dir = $d; Depth = ($item.Depth + 1) })
                }
            }
        } catch { }
    }
    foreach ($fi in ($candidates | Sort-Object FullName)) {
        $h = Get-N64RomSha1 $fi.FullName
        if ($h -and $KnownRoms.ContainsKey($h)) {
            $meta = $KnownRoms[$h]
            if (-not $found.ContainsKey($meta.Id)) {
                $found[$meta.Id] = [pscustomobject]@{
                    Id   = $meta.Id
                    Name = $meta.Name
                    Path = $fi.FullName
                    File = $fi.Name
                }
            }
        }
    }
    return $found
}

# ---------------------------------------------------------------------------------------------------------------- step 1
function Test-Computer {
    Step '1. Checking this computer'
    if (-not [Environment]::Is64BitOperatingSystem) {
        Fail 'This setup requires 64-bit Windows 10 or 11.'
    }
    if ([Environment]::OSVersion.Version.Major -lt 10) {
        Fail 'This setup requires Windows 10 or Windows 11.'
    }
    if (-not $AppDir) {
        Fail "Could not find build.sh in '$Kit' or '$Kit\app'. Make sure you unzipped the entire archive."
    }
    Say ('   kit folder: ' + $Kit)
    if ($Kit.Length -gt 120 -and -not $AllowLongPath) {
        Fail ("The folder path is quite long ({0} characters):`n   {1}`nMove the folder to a short path such as C:\KyujoTrilogy and run Setup.bat again (or pass -AllowLongPath)." -f $Kit.Length, $Kit)
    }
    foreach ($d in @($Work, $Logs, $Game)) { [void][IO.Directory]::CreateDirectory($d) }
}

# ---------------------------------------------------------------------------------------------------------------- step 2
function Select-RomFolder {
    Step '2. Selecting your game files folder'
    $dir = $Roms
    if ($dir) {
        $dir = $dir.Trim('"', ' ')
        if (Test-Path -LiteralPath $dir -PathType Leaf) {
            $dir = Split-Path -Parent (Resolve-Path -LiteralPath $dir).ProviderPath
        } elseif (Test-Path -LiteralPath $dir -PathType Container) {
            $dir = (Resolve-Path -LiteralPath $dir).ProviderPath
        } else {
            Fail "The folder or file does not exist: $dir"
        }
    } else {
        # Check if user already placed ROMs in <Kit>\roms
        $localRoms = Join-Path $Kit 'roms'
        if (Test-Path -LiteralPath $localRoms -PathType Container) {
            $probe = Scan-RomFolder $localRoms
            if ($probe.Count -gt 0) {
                Say ('   Found game files in ' + $localRoms) 'Green'
                $dir = $localRoms
            }
        }
    }

    while ($true) {
        if (-not $dir) {
            Say '   Choose the folder that holds your Pokemon Stadium ROM files (.z64, .n64 or .v64).'
            Say '   Your files are only read, never modified or uploaded.'
            try {
                Add-Type -AssemblyName System.Windows.Forms
                $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
                $dlg.Description = 'Select the folder containing your Pokemon Stadium ROM files'
                $dlg.ShowNewFolderButton = $false
                if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
                    $dir = $dlg.SelectedPath
                }
            } catch { $dir = '' }
            if (-not $dir) {
                $dir = (Read-Host '   Type or paste the full path to your ROMs folder').Trim('"', ' ')
            }
            if (-not $dir -or -not (Test-Path -LiteralPath $dir -PathType Container)) {
                Fail "No valid ROM folder was selected: $dir"
            }
            $dir = (Resolve-Path -LiteralPath $dir).ProviderPath
        }

        Say ('   Scanning: ' + $dir)
        $found = Scan-RomFolder $dir
        foreach ($id in @('kyujo0', 'kyujo', 'kyujo2')) {
            if ($found.ContainsKey($id)) {
                Say ('   [OK]      ' + $found[$id].Name + '  (' + $found[$id].File + ')') 'Green'
            } else {
                $label = switch ($id) {
                    'kyujo0' { 'Pokemon Stadium (Japan)' }
                    'kyujo'  { 'Pokemon Stadium (USA) [Rev 0, 1 or 2]' }
                    'kyujo2' { 'Pokemon Stadium 2 (USA)' }
                }
                Say ('   [MISSING] ' + $label) 'Yellow'
            }
        }

        if ($found.ContainsKey('kyujo') -and $found.ContainsKey('kyujo2')) {
            return [pscustomobject]@{ Folder = $dir; Found = $found; MissingForS2 = $false }
        }

        Say ''
        Say '   ==========================================================================' 'Yellow'
        Say '   WARNING: Pokemon Stadium 2 WILL NOT BE INCLUDED in this build!' 'Yellow'
        Say '   Building Pokemon Stadium 2 requires BOTH of these ROMs in this folder:' 'Yellow'
        if (-not $found.ContainsKey('kyujo'))  { Say '     - Pokemon Stadium (USA) [Rev 0, Rev 1, or Rev 2]  (missing)' 'Yellow' }
        if (-not $found.ContainsKey('kyujo2')) { Say '     - Pokemon Stadium 2 (USA)                         (missing)' 'Yellow' }
        Say '   ==========================================================================' 'Yellow'
        $ans = Read-Host '   Pick a different folder? [Y/n]'
        if ($ans -eq '' -or $ans -match '^[yY]') {
            $dir = ''
            continue
        }
        return [pscustomobject]@{ Folder = $dir; Found = $found; MissingForS2 = $true }
    }
}

# ---------------------------------------------------------------------------------------------------------------- step 3
function Get-WslDistros {
    $env:WSL_UTF8 = '1'
    $r = Invoke-Capture 'wsl.exe' @('-l', '-q')
    if ($r.Code -ne 0) { return @() }
    $list = @()
    foreach ($line in $r.Lines) {
        $name = ($line -replace '[^\x20-\x7E]', '').Trim()
        if ($name -and ($name -notlike 'docker-desktop*') -and ($name -notlike 'rancher-desktop*')) {
            $list += $name
        }
    }
    return @($list)
}

function Ensure-Wsl {
    Step '3. Checking WSL (Windows Subsystem for Linux)'
    $wslCmd = Get-Command 'wsl.exe' -ErrorAction SilentlyContinue
    if (-not $wslCmd) {
        Fail 'wsl.exe was not found. Make sure Windows 10 (version 2004+) or Windows 11 is updated, then run "wsl --install" in an Administrator PowerShell.'
    }

    $distros = @(Get-WslDistros)
    if ($distros.Count -eq 0) {
        Say '   No Linux distribution is installed in WSL yet.' 'Yellow'
        Say '   Building all three games (especially Pokemon Stadium 2) uses Linux build tools via Microsoft WSL.'
        Say '   This setup can install Ubuntu in WSL for you automatically (needs Administrator permission once).'
        $ans = Read-Host '   Install WSL with Ubuntu now? [Y/n]'
        if ($ans -eq '' -or $ans -match '^[yY]') {
            Say '   Launching WSL installer...'
            Start-Process 'wsl.exe' -ArgumentList '--install', '-d', 'Ubuntu' -Verb RunAs -Wait
            Say ''
            Say '   WSL installation was started.' 'Green'
            Say '   1. If Windows asks to restart your PC, restart now.'
            Say '   2. Open "Ubuntu" from the Start menu once and create a Linux username and password.'
            Say '   3. Double-click Setup.bat again to build Pokemon Stadium Trilogy.'
            exit 0
        }
        Fail 'WSL with Debian or Ubuntu is required to build Pokemon Stadium Trilogy on Windows.'
    }

    $chosen = ''
    if ($Distro) {
        if ($distros -contains $Distro) { $chosen = $Distro }
        else { Fail ("WSL distribution '$Distro' was not found. Available: " + ($distros -join ', ')) }
    } else {
        # Prefer Debian or Ubuntu (apt-based, matching the build scripts)
        foreach ($d in $distros) { if ($d -match '^(?i)(debian|ubuntu)') { $chosen = $d; break } }
        if (-not $chosen) { $chosen = $distros[0] }
    }
    Say ('   Using WSL distribution: ' + $chosen) 'Green'

    # Quick sanity check that WSL starts and has bash + apt-get
    $probe = Invoke-Capture 'wsl.exe' @('-d', $chosen, '-e', 'bash', '-lc', 'echo WSL_OK; id -un')
    if ($probe.Code -ne 0 -or $probe.Text -notmatch 'WSL_OK') {
        Fail ("Could not start WSL distribution '$chosen'.`nOpen '$chosen' from the Start menu once to finish its initial user setup, then run Setup.bat again.`nDetails: " + $probe.Text)
    }

    # Check required build tools inside WSL (works on both Ubuntu and Debian)
    $needCmds = 'git clang ld.lld llvm-ar llvm-ranlib llvm-dlltool llvm-readobj cmake ninja make python3 curl unzip patch sha1sum mips-linux-gnu-ld'
    $aptPkgs  = 'git clang lld llvm cmake ninja-build make python3 python3-venv python3-pil curl unzip patch squashfs-tools binutils-mips-linux-gnu libsdl2-dev'
    if ($Target -eq 'windows' -or $Target -eq 'all') {
        $needCmds += ' x86_64-w64-mingw32-g++-posix'
        $aptPkgs  += ' g++-mingw-w64-x86-64-posix'
    }
    if ($Target -eq 'android' -or $Target -eq 'all') {
        $needCmds += ' java javac keytool'
        $aptPkgs  += ' default-jdk-headless'
    }
    if ($Target -eq 'switch' -or $Target -eq 'all') {
        $aptPkgs  += ' wget'
    }
    $checkBody = @"
missing=''
for c in $needCmds; do
    command -v "`$c" >/dev/null 2>&1 || missing="`$missing `$c"
done
python3 -c 'import venv, PIL' >/dev/null 2>&1 || missing="`$missing python3-venv/pil"
[ -f /usr/include/SDL2/SDL.h ] || missing="`$missing libsdl2-dev"
echo "MISSING:`$missing"
"@
    $chk = Invoke-WslScriptCapture $chosen $checkBody
    $missingLine = ($chk.Lines | Where-Object { $_ -like 'MISSING:*' } | Select-Object -First 1)
    $missing = if ($missingLine) { $missingLine.Substring(8).Trim() } else { '' }
    if ($missing) {
        Say ('   Missing build tools in WSL: ' + $missing) 'Yellow'
        Say '   Installing them once via sudo apt-get (enter your WSL Linux password if asked)...'
        $installCode = Invoke-WslScript $chosen "sudo apt-get update && sudo apt-get install -y $aptPkgs"
        if ($installCode -ne 0) {
            Fail ("Could not install the required packages inside WSL '$chosen'.`nYou can also install them manually in WSL with:`n   sudo apt update && sudo apt install $aptPkgs")
        }
        Say '   Build tools installed.' 'Green'
    } else {
        Say '   All Linux build tools are already installed in WSL.' 'Green'
    }
    return $chosen
}

function Convert-ToWslPath([string]$DistroName, [string]$WinPath) {
    # Pass forward slashes and use -e (--exec) so WSL never runs a shell that strips backslashes.
    $fwd = $WinPath.Replace('\', '/')
    $r = Invoke-Capture 'wsl.exe' @('-d', $DistroName, '-e', 'wslpath', '-a', '-u', $fwd)
    if ($r.Code -ne 0) { Fail ("Could not convert path to WSL: $WinPath`n" + $r.Text) }
    $p = ($r.Lines | Where-Object { $_.Trim() -ne '' } | Select-Object -Last 1).Trim()
    return $p
}

function Write-WslTempScript([string]$ScriptBody) {
    # Write pure LF (no BOM) so bash never chokes on CRLF line endings or PowerShell 5.1 argument quoting.
    $lf = $ScriptBody.Replace("`r`n", "`n").Replace("`r", "`n") + "`n"
    $tmpWin = Join-Path $Work 'wsl-step.sh'
    [IO.File]::WriteAllText($tmpWin, $lf, (New-Object System.Text.UTF8Encoding($false)))
    return $tmpWin
}

function Invoke-WslScript([string]$DistroName, [string]$ScriptBody) {
    $tmpWin = Write-WslTempScript $ScriptBody
    $tmpWsl = Convert-ToWslPath $DistroName $tmpWin
    try {
        return (Invoke-Interactive 'wsl.exe' @('-d', $DistroName, '-e', 'bash', '-l', $tmpWsl))
    } finally {
        Remove-Item -Force -ErrorAction SilentlyContinue $tmpWin
    }
}

function Invoke-WslScriptCapture([string]$DistroName, [string]$ScriptBody) {
    $tmpWin = Write-WslTempScript $ScriptBody
    $tmpWsl = Convert-ToWslPath $DistroName $tmpWin
    try {
        return (Invoke-Capture 'wsl.exe' @('-d', $DistroName, '-e', 'bash', '-l', $tmpWsl))
    } finally {
        Remove-Item -Force -ErrorAction SilentlyContinue $tmpWin
    }
}

# ---------------------------------------------------------------------------------------------------------------- step 4 & 5
function Invoke-WslBuild([string]$DistroName, [string]$RomFolder, [bool]$AllowMissing) {
    Step '4. Preparing the standalone source inside WSL'
    $wslApp  = Convert-ToWslPath $DistroName $AppDir
    $wslRoms = Convert-ToWslPath $DistroName $RomFolder
    $wslLog  = Convert-ToWslPath $DistroName $BuildLog

    $rebuildFlag = if ($Rebuild) { '1' } else { '0' }
    $syncScript = @"
set -euo pipefail
BASE="`$HOME/.local/share/kyujo-trilogy-build"
SRC="`$BASE/src"
WORK="`$BASE/work"
if [ "$rebuildFlag" = "1" ]; then
    echo "   -Rebuild: clearing previous WSL build folder..."
    rm -rf "`$SRC"
fi
mkdir -p "`$SRC" "`$WORK"
python3 -I $(Quote-Bash "$wslApp/tools/sync_tree.py") sync $(Quote-Bash "$wslApp") "`$SRC"
chmod +x "`$SRC"/build.sh "`$SRC"/build-*.sh "`$SRC"/tools/*.sh "`$SRC"/tools/*.py 2>/dev/null || true
echo "   Source synced to `$SRC (fast Linux filesystem)."
"@
    $syncCode = Invoke-WslScript $DistroName $syncScript
    if ($syncCode -ne 0) { Fail ("Failed to copy the standalone source into WSL (exit code $syncCode).") }

    Step ("5. Building Pokemon Stadium Trilogy ($Target) on this computer")
    Say '   The first run downloads the pinned upstream decompilations and build tools (about 6 GB)'
    Say '   and takes roughly 20 to 40 minutes. Later runs reuse the cache and are much faster.'
    Say ('   Full log: ' + $BuildLog)
    Say ''

    $extraArg = if ($AllowMissing) { ' --allow-missing-roms' } else { '' }
    $buildScript = @"
set -o pipefail
BASE="`$HOME/.local/share/kyujo-trilogy-build"
cd "`$BASE/src"
export KYUJO_TRILOGY_WORK="`$BASE/work"
bash ./build.sh $(Quote-Bash $Target) --roms $(Quote-Bash $wslRoms)$extraArg 2>&1 | tee $(Quote-Bash $wslLog)
"@
    $code = Invoke-WslScript $DistroName $buildScript
    if ($code -ne 0) {
        Fail ("The build failed (exit code $code).`nCheck the log files:`n   $BuildLog`n   $SetupLog")
    }
}

# ---------------------------------------------------------------------------------------------------------------- step 6
function Install-Outputs([string]$DistroName, [string]$RomFolder) {
    Step '6. Installing into this folder'
    $wslGame = Convert-ToWslPath $DistroName $Game
    $wslPkg  = Convert-ToWslPath $DistroName $Packages

    if ($Target -eq 'windows' -or $Target -eq 'all') {
        $copyWin = @"
set -euo pipefail
DIST="`$HOME/.local/share/kyujo-trilogy-build/src/dist/KyujoTrilogy-Windows"
[ -f "`$DIST/KyujoTrilogy.exe" ] || { echo "Missing built KyujoTrilogy.exe in `$DIST" >&2; exit 1; }
mkdir -p $(Quote-Bash $wslGame) $(Quote-Bash "$wslGame/roms")
cp -f "`$DIST/KyujoTrilogy.exe" $(Quote-Bash "$wslGame/KyujoTrilogy.exe")
for f in README.txt LICENSE NOTICE.md THIRD-PARTY.md trilogy-default.cfg; do
    [ -f "`$DIST/`$f" ] && cp -f "`$DIST/`$f" $(Quote-Bash $wslGame)/
done
if [ -d "`$DIST/licenses" ]; then
    rm -rf $(Quote-Bash "$wslGame/licenses")
    cp -rf "`$DIST/licenses" $(Quote-Bash "$wslGame/licenses")
fi
"@
        $rc = Invoke-WslScript $DistroName $copyWin
        if ($rc -ne 0) { Fail 'Failed to copy KyujoTrilogy.exe into Game\.' }

        $exe = Join-Path $Game 'KyujoTrilogy.exe'
        if (-not (Test-Path -LiteralPath $exe)) { Fail "Expected executable not found: $exe" }

        # Ensure trilogy-default.cfg points cleanly to the Windows ROM folder
        $defCfg = Join-Path $Game 'trilogy-default.cfg'
        if (-not (Test-Path -LiteralPath $defCfg) -or ((Get-Content -Raw $defCfg) -notmatch 'rom_dir=')) {
            $cfgText = "# First-start settings written by Windows Setup.`r`nrom_dir=$RomFolder`r`n"
            [IO.File]::WriteAllText($defCfg, $cfgText, (New-Object System.Text.UTF8Encoding($false)))
        }

        Say ('   Installed: ' + $exe) 'Green'
        try {
            $shell = New-Object -ComObject WScript.Shell
            $link = $shell.CreateShortcut((Join-Path $Kit 'Play Kyujo Trilogy.lnk'))
            $link.TargetPath = $exe
            $link.WorkingDirectory = $Game
            $link.IconLocation = $exe + ',0'
            $link.Description = 'Pokemon Stadium Trilogy'
            $link.Save()
            Say '   Shortcut:  Play Kyujo Trilogy.lnk (in this folder)' 'Green'
        } catch {
            Say '   (Could not create shortcut; launch Game\KyujoTrilogy.exe directly.)' 'Yellow'
        }
    }

    if ($Target -ne 'windows') {
        [void][IO.Directory]::CreateDirectory($Packages)
        $copyExtra = @"
set -euo pipefail
DIST="`$HOME/.local/share/kyujo-trilogy-build/src/dist"
mkdir -p $(Quote-Bash $wslPkg)
for f in KyujoTrilogy-Linux.tar.gz KyujoTrilogy-x86_64.AppImage KyujoTrilogy-Android.apk KyujoTrilogy-Switch.zip KyujoTrilogy-Windows.zip; do
    [ -f "`$DIST/`$f" ] && cp -f "`$DIST/`$f" $(Quote-Bash $wslPkg)/ && echo "   Copied `$f -> Packages\\"
done
"@
        [void](Invoke-WslScript $DistroName $copyExtra)
    }
}

# ---------------------------------------------------------------------------------------------------------------- main
try {
    [void][IO.Directory]::CreateDirectory($Logs)
    Say ('Pokemon Stadium Trilogy - Windows Setup (' + (Get-Date -Format 'yyyy-MM-dd HH:mm') + ')')
    Test-Computer
    $romInfo = Select-RomFolder
    $distro  = Ensure-Wsl
    Invoke-WslBuild $distro $romInfo.Folder ([bool]$romInfo.MissingForS2)
    Install-Outputs $distro $romInfo.Folder

    Say ''
    if ($Target -eq 'windows' -or $Target -eq 'all') {
        Say 'Done! Start the game with "Play Kyujo Trilogy" in this folder (or Game\KyujoTrilogy.exe).' 'Green'
        Say 'Your saves and settings are kept in Game\saves\ and Game\trilogy.cfg.'
        if (-not $NoLaunch) {
            $answer = Read-Host 'Start Pokemon Stadium Trilogy now? [Y/n]'
            if ($answer -eq '' -or $answer -match '^[yY]') {
                Start-Process -FilePath (Join-Path $Game 'KyujoTrilogy.exe') -WorkingDirectory $Game
            }
        }
    } else {
        Say ('Done! Your built package(s) are in: ' + $Packages) 'Green'
    }
    exit 0
} catch {
    Say ''
    Say ('SETUP STOPPED: ' + $_.Exception.Message) 'Red'
    Say ('Log file: ' + $SetupLog) 'Red'
    exit 1
}
