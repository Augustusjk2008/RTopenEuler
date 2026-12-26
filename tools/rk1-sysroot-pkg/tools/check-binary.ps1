# Check that built programs and shared libraries can run on an RK1 with openEuler 22.03 LTS SP3:
#   check-binary.cmd <file> [<file> ...]
# For each file: AArch64 ELF; program loader /lib/ld-linux-aarch64.so.1; every library version it
# needs (GLIBC_x, GLIBCXX_x, CXXABI_x, GCC_x, ...) exists in the board's libraries (board-abi.txt);
# every library it needs is on the board (board-libs.txt) or noted as one you must deploy yourself;
# no Windows path in RPATH/RUNPATH. Exit code 0 when every file passes.
param(
    [Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)]
    [string[]]$Files
)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'common.ps1'))

$readelf = Find-Rk1Tool 'readelf'
if (-not $readelf) {
    Write-Host '[错误] 在 PATH 中找不到 aarch64-none-linux-gnu-readelf（Arm GNU Toolchain 的一部分），请先运行 setup.cmd 检查。' -ForegroundColor Red
    exit 2
}

function Invoke-Readelf {
    # Windows PowerShell 5.1 turns a native program's error output into a terminating error when
    # $ErrorActionPreference is Stop, so run readelf with Continue and check the exit code instead.
    param([string[]]$Arguments)
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { $output = & $readelf @Arguments 2>$null } finally { $ErrorActionPreference = $saved }
    return $output
}

# Library versions provided by the board: "<soname> <version> <version> ..."
$abi = @{}
foreach ($line in [IO.File]::ReadAllLines((Join-Path $Rk1Sdk 'board-abi.txt'))) {
    if (-not $line -or $line.StartsWith('#')) { continue }
    $parts = $line.Split([char[]]@(' '), [StringSplitOptions]::RemoveEmptyEntries)
    $set = New-Object 'System.Collections.Generic.HashSet[string]'
    for ($i = 1; $i -lt $parts.Length; $i++) { [void]$set.Add($parts[$i]) }
    $abi[$parts[0]] = $set
}
# Every shared library file name present in the 1.0 image.
$boardLibs = New-Object 'System.Collections.Generic.HashSet[string]'
foreach ($line in [IO.File]::ReadAllLines((Join-Path $Rk1Sdk 'board-libs.txt'))) {
    if ($line -and -not $line.StartsWith('#')) { [void]$boardLibs.Add($line.Trim()) }
}

function Get-MaxVersion {
    # Highest version with the same prefix (for example GLIBCXX_) that the board library provides.
    param($Set, [string]$Prefix)
    $best = $null
    foreach ($v in $Set) {
        if (-not $v.StartsWith($Prefix)) { continue }
        $number = $v.Substring($Prefix.Length)
        if ($number -notmatch '^[0-9]+(\.[0-9]+)*$') { continue }
        $parsed = [version]($number + $(if ($number.Contains('.')) { '' } else { '.0' }))
        if (-not $best -or $parsed -gt $best[0]) { $best = @($parsed, $v) }
    }
    if ($best) { return $best[1] }
    return $null
}

$failed = 0
foreach ($f in $Files) {
    $errors = New-Object System.Collections.Generic.List[string]
    $notes = New-Object System.Collections.Generic.List[string]
    if (-not (Test-Path -LiteralPath $f -PathType Leaf)) {
        Write-Host "[失败] $f" -ForegroundColor Red
        Write-Host '       文件不存在。'
        $failed++
        continue
    }
    $header = (Invoke-Readelf @('-h', $f) | Out-String)
    if ($LASTEXITCODE -ne 0 -or $header -notmatch 'Class:\s+ELF64') {
        Write-Host "[失败] $f" -ForegroundColor Red
        Write-Host '       不是 64 位 ELF 文件（板子上的程序或共享库）。'
        $failed++
        continue
    }
    if ($header -notmatch 'Machine:\s+AArch64') { $errors.Add('不是 AArch64（64 位 ARM）程序，板子无法运行。') }

    $segments = (Invoke-Readelf @('-lW', $f) | Out-String)
    if ($segments -match 'Requesting program interpreter: ([^\]]+)\]') {
        if ($Matches[1] -ne '/lib/ld-linux-aarch64.so.1') {
            $errors.Add("程序加载器是 $($Matches[1])，板子上是 /lib/ld-linux-aarch64.so.1。")
        }
    }

    $needed = New-Object System.Collections.Generic.List[string]
    foreach ($line in (Invoke-Readelf @('-dW', $f))) {
        if ($line -match '\(NEEDED\)\s+Shared library: \[(.+)\]') {
            $needed.Add($Matches[1])
        } elseif ($line -match '\((RPATH|RUNPATH)\)\s+Library r\w*path: \[(.*)\]') {
            $paths = $Matches[2]
            if ($paths -match '(^|:)[A-Za-z]:[\\/]' -or $paths.Contains('\') -or $paths -match 'sysroot') {
                $errors.Add("库搜索路径 $($Matches[1]) 中含有电脑上的路径：$paths")
            }
        }
    }
    foreach ($lib in $needed) {
        if ($abi.ContainsKey($lib) -or $boardLibs.Contains($lib)) { continue }
        if ($lib -eq 'libMB_DDF.so.1') {
            $notes.Add('需要 libMB_DDF.so.1：先在板子上安装 MB_DDF（mb_ddf 包中的 install.sh），或把它和程序放在一起。')
        } else {
            $notes.Add("需要 $lib，板子的系统里没有，必须和程序一起部署（并让程序能找到它）。")
        }
    }

    # Version needs: "File: libstdc++.so.6" followed by "Name: GLIBCXX_3.4.21" lines.
    $inNeeds = $false
    $current = $null
    foreach ($line in (Invoke-Readelf @('-VW', $f))) {
        if ($line -match "^Version needs section") { $inNeeds = $true; continue }
        if ($line -match "^Version (definition|symbols) section") { $inNeeds = $false; continue }
        if (-not $inNeeds) { continue }
        if ($line -match 'File: (\S+)') { $current = $Matches[1]; continue }
        if ($line -match 'Name: (\S+)' -and $current) {
            $version = $Matches[1]
            if ($abi.ContainsKey($current)) {
                if (-not $abi[$current].Contains($version)) {
                    $prefix = ($version -replace '[0-9.]+$', '')
                    $max = Get-MaxVersion $abi[$current] $prefix
                    $have = '没有这一类版本'
                    if ($max) { $have = "最高只有 $max" }
                    $errors.Add("需要 $current 的 $version，板子上的 $current $have。")
                }
            }
        }
    }

    if ($errors.Count -eq 0) {
        Write-Host "[通过] $f" -ForegroundColor Green
    } else {
        Write-Host "[失败] $f" -ForegroundColor Red
        $failed++
    }
    foreach ($e in $errors) { Write-Host "       $e" }
    foreach ($n in $notes) { Write-Host "       提示：$n" -ForegroundColor Yellow }
}

if ($failed -gt 0) { exit 1 }
exit 0
