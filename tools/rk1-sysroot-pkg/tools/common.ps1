# Shared helpers for the RK1 sysroot package scripts. Works in Windows PowerShell 5.1 and PowerShell 7.
# Dot-source it from a script in the package:  . ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))

$Rk1Triple = 'aarch64-none-linux-gnu'
$Rk1OnWindows = ($env:OS -eq 'Windows_NT')
$Rk1Exe = ''
if ($Rk1OnWindows) { $Rk1Exe = '.exe' }

# The package root is the parent of this tools folder.
$Rk1Sdk = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).ProviderPath
if (-not (Test-Path -LiteralPath (Join-Path $Rk1Sdk 'rk1-toolchain.cmake'))) {
    throw "找不到 rk1-toolchain.cmake：$Rk1Sdk 不是 RK1 sysroot 包的目录。"
}

function Find-Rk1Tool {
    # Full path of aarch64-none-linux-gnu-<Name>, searched in RK1_ARM_TOOLCHAIN and PATH.
    # Each folder is tried as given and with \bin appended, so PATH may hold the Arm GNU
    # Toolchain install folder itself or its bin folder.
    param([string]$Name)
    $file = "$Rk1Triple-$Name$Rk1Exe"
    $dirs = New-Object System.Collections.Generic.List[string]
    if ($env:RK1_ARM_TOOLCHAIN) { $dirs.Add($env:RK1_ARM_TOOLCHAIN) }
    foreach ($d in ($env:PATH -split [regex]::Escape([string][IO.Path]::PathSeparator))) { $dirs.Add($d) }
    foreach ($d in $dirs) {
        $d = $d.Trim().Trim('"')
        if (-not $d) { continue }
        foreach ($candidate in @((Join-Path $d $file), (Join-Path (Join-Path $d 'bin') $file))) {
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                return (Resolve-Path -LiteralPath $candidate).ProviderPath
            }
        }
    }
    return $null
}

function Write-Rk1Rsp {
    # Response files for command-line builds:  aarch64-none-linux-gnu-g++ "@<package>\rk1-cxx.rsp" ...
    # They hold absolute paths, so they are rewritten whenever setup runs (for example after moving the package).
    $s = ($Rk1Sdk -replace '\\', '/') + '/sysroot'
    $common = @(
        "--sysroot=$s",
        "-isystem $s/usr/local/include",
        "-L$s/usr/lib64",
        "-L$s/usr/local/lib"
    )
    $cxx = @(
        '-nostdinc++',
        "-isystem $s/usr/include/c++/10.3.1",
        "-isystem $s/usr/include/c++/10.3.1/aarch64-linux-gnu",
        "-isystem $s/usr/include/c++/10.3.1/backward"
    ) + $common
    $utf8 = New-Object System.Text.UTF8Encoding($false)
    [IO.File]::WriteAllText((Join-Path $Rk1Sdk 'rk1-c.rsp'), (($common -join "`n") + "`n"), $utf8)
    [IO.File]::WriteAllText((Join-Path $Rk1Sdk 'rk1-cxx.rsp'), (($cxx -join "`n") + "`n"), $utf8)
}
