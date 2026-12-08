# Shared helpers for the rk1-irtos-1.0 scripts. Works in Windows PowerShell 5.1 and PowerShell 7.
# Dot-source it from a script in the package:  . ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))

$Rk1Triple = 'aarch64-none-linux-gnu'
$Rk1OnWindows = ($env:OS -eq 'Windows_NT')
$Rk1Exe = ''
if ($Rk1OnWindows) { $Rk1Exe = '.exe' }

# The package root is the parent of this tools folder.
$Rk1Sdk = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).ProviderPath
if (-not (Test-Path -LiteralPath (Join-Path $Rk1Sdk 'rk1-toolchain.cmake'))) {
    throw "找不到 rk1-toolchain.cmake：$Rk1Sdk 不是 rk1-irtos-1.0 工具链包的目录。"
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

function Get-Rk1Board {
    # Board address: the -Board argument, else RK1_BOARD, else the debug port's factory address.
    param([string]$Board)
    if ($Board) { return $Board }
    if ($env:RK1_BOARD) { return $env:RK1_BOARD }
    return '192.168.137.100'
}

function Get-Rk1SshOptions {
    # Options for ssh and sftp. RK1_SSH_OPTIONS adds more, separated by spaces (for example
    # "-i C:\keys\rk1 -o Port=2222").
    param([int]$Port)
    $opts = New-Object System.Collections.Generic.List[string]
    $opts.Add('-o'); $opts.Add('StrictHostKeyChecking=accept-new')
    $opts.Add('-o'); $opts.Add('ConnectTimeout=10')
    if ($Port -gt 0) { $opts.Add('-o'); $opts.Add("Port=$Port") }
    if ($env:RK1_SSH_OPTIONS) {
        foreach ($o in ($env:RK1_SSH_OPTIONS -split '\s+')) { if ($o) { $opts.Add($o) } }
    }
    return ,$opts.ToArray()
}

function Invoke-Rk1Native {
    # Run a program and return its exit code. Windows PowerShell 5.1 would turn the program's
    # error output into a terminating error when $ErrorActionPreference is Stop.
    param([string]$Program, [string[]]$Arguments)
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $Program @Arguments | Out-Host; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $saved }
    return $code
}

function Invoke-Rk1Remote {
    # Run a shell command on the board (key log-in, no password prompt); returns the exit code.
    # Keep double quotes out of $Command: Windows PowerShell 5.1 passes them to ssh unescaped.
    param([string]$Target, [string[]]$Options, [string]$Command)
    return (Invoke-Rk1Native 'ssh' ($Options + @('-o', 'BatchMode=yes', $Target, $Command)))
}

function Test-Rk1RemoteName {
    # File and folder names used on the board: letters, digits and . _ + - only.
    param([string]$Name)
    return ($Name -match '^[A-Za-z0-9._+-]+$')
}

function Send-Rk1Files {
    # Upload files to a board folder (created if missing) and make them executable. Each file goes
    # to a temporary name first and is then renamed, so a program that is still running on the
    # board can be replaced, and a broken connection never leaves half a file under the real name.
    param([string]$Target, [string[]]$Options, [string[]]$Files, [string]$Dest)
    $code = Invoke-Rk1Remote $Target $Options "mkdir -p $Dest"
    if ($code -ne 0) { return $code }
    $lines = New-Object System.Collections.Generic.List[string]
    foreach ($f in $Files) {
        $local = ((Resolve-Path -LiteralPath $f).ProviderPath -replace '\\', '/')
        $name = Split-Path -Leaf $f
        $temp = "$Dest/.$name.upload-" + [Guid]::NewGuid().ToString('N').Substring(0, 8)
        $lines.Add("put `"$local`" $temp")
        $lines.Add("chmod 755 $temp")
        $lines.Add("rename $temp $Dest/$name")
    }
    $batch = Join-Path ([IO.Path]::GetTempPath()) ('rk1-sftp-' + [Guid]::NewGuid().ToString('N') + '.txt')
    [IO.File]::WriteAllText($batch, (($lines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
    try {
        $code = Invoke-Rk1Native 'sftp' ($Options + @('-b', $batch, $Target))
    } finally {
        Remove-Item -LiteralPath $batch -ErrorAction SilentlyContinue
    }
    return $code
}

function Set-Rk1BoardTime {
    # Set the board clock to this PC's time (UTC seconds), for correct time stamps in logs.
    param([string]$Target, [string[]]$Options)
    $epoch = [long](([DateTime]::UtcNow - (New-Object DateTime(1970, 1, 1, 0, 0, 0, [DateTimeKind]::Utc))).TotalSeconds)
    Write-Host '把板子的时间设为本机时间 ...'
    return (Invoke-Rk1Remote $Target $Options "date -s @$epoch")
}

function Write-Rk1ConnectionHelp {
    param([string]$Board)
    Write-Host ''
    Write-Host '[失败] 没有连上板子或命令没有完成。常见原因：' -ForegroundColor Red
    Write-Host '  1. 还没有设置免密登录：先运行 tools\ssh-key.cmd（只需一次）。'
    Write-Host "  2. 板子地址不对或网线没连：确认能 ping 通 $Board（调试网口出厂地址 192.168.137.100）。"
    Write-Host '  3. 板子重新烧写过，主机指纹变了：运行 tools\ssh-key.cmd -ResetHostKey。'
}

function Get-Rk1RemoteOutput {
    # Run a shell command on the board and return @{ Code = exit code; Output = its text }.
    param([string]$Target, [string[]]$Options, [string]$Command)
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & ssh @Options -o BatchMode=yes $Target $Command 2>$null
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = $saved }
    return @{ Code = $code; Output = (($out | Out-String).Trim()) }
}
