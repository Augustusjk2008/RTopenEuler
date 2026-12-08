# Self-test of the rk1-irtos-1.0 toolchain package on this PC (run selftest.cmd after setup.cmd).
# Builds the examples with the compiler directly and, when CMake is on PATH, with CMake and Ninja,
# then checks every result with tools\check-binary.ps1. Nothing is sent to the board.
param([switch]$KeepOutput)
$ErrorActionPreference = 'Stop'
. ([IO.Path]::Combine($PSScriptRoot, 'tools', 'common.ps1'))

$gcc = Find-Rk1Tool 'gcc'
$gxx = Find-Rk1Tool 'g++'
if (-not $gcc -or -not $gxx) {
    Write-Host '[错误] 在 PATH 中找不到 Arm GNU Toolchain 的 aarch64-none-linux-gnu-gcc/g++，请先运行 setup.cmd。' -ForegroundColor Red
    exit 1
}
Write-Rk1Rsp
$rspC = Join-Path $Rk1Sdk 'rk1-c.rsp'
$rspCxx = Join-Path $Rk1Sdk 'rk1-cxx.rsp'
$examples = Join-Path $Rk1Sdk 'examples'
$out = Join-Path ([IO.Path]::GetTempPath()) ('rk1-selftest-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $out | Out-Null
$checker = [IO.Path]::Combine($Rk1Sdk, 'tools', 'check-binary.ps1')
$failures = New-Object System.Collections.Generic.List[string]

function Invoke-Step {
    # Run a native command; record a failure when it exits with a non-zero code.
    param([string]$Title, [string]$Program, [string[]]$Arguments)
    Write-Host "== $Title"
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    # Out-Host: the program's output goes to the screen, not into this function's return value.
    try { & $Program @Arguments | Out-Host; $code = $LASTEXITCODE } finally { $ErrorActionPreference = $saved }
    if ($code -ne 0) { $failures.Add("$Title（退出码 $code）") }
    return ($code -eq 0)
}

function Test-Binaries {
    param([string]$Title, [string[]]$Paths)
    Write-Host "== $Title"
    & $checker @Paths | Out-Host
    if ($LASTEXITCODE -ne 0) { $failures.Add($Title) }
}

# 1. Compiler and response files only.
$hello = Join-Path $examples 'hello'
$mbddf = Join-Path $examples 'mbddf'
$built = @()
if (Invoke-Step '编译 C 示例' $gcc @("@$rspC", '-O2', (Join-Path $hello 'hello.c'), '-o', (Join-Path $out 'hello-c'))) {
    $built += (Join-Path $out 'hello-c')
}
if (Invoke-Step '编译 C++ 示例' $gxx @("@$rspCxx", '-std=c++17', '-O2', '-pthread', (Join-Path $hello 'hello.cpp'), '-o', (Join-Path $out 'hello-cxx'))) {
    $built += (Join-Path $out 'hello-cxx')
}
if (Invoke-Step '编译 MB_DDF 示例' $gxx @("@$rspCxx", '-std=c++17', '-O2', '-pthread', (Join-Path $mbddf 'mbddf_demo.cpp'), '-lMB_DDF', '-o', (Join-Path $out 'mbddf-demo'))) {
    $built += (Join-Path $out 'mbddf-demo')
}
if ($built.Count -gt 0) { Test-Binaries '检查命令行编译的程序' $built }

# 2. CMake with Ninja, as the presets and VS Code do.
$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) {
    Write-Host '== 跳过 CMake 测试：PATH 中没有 cmake。' -ForegroundColor Yellow
} else {
    $ninja = Join-Path (Join-Path $Rk1Sdk 'tools') "ninja$Rk1Exe"
    if (-not (Test-Path -LiteralPath $ninja)) {
        $found = Get-Command ninja -ErrorAction SilentlyContinue
        if ($found) { $ninja = $found.Path }
    }
    $toolchain = Join-Path $Rk1Sdk 'rk1-toolchain.cmake'
    foreach ($name in @('hello', 'mbddf', 'app')) {
        $build = Join-Path $out "cmake-$name"
        $ok = Invoke-Step "CMake 配置 examples\$name" $cmake.Path @('-S', (Join-Path $examples $name), '-B', $build, '-G', 'Ninja',
            "-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_TOOLCHAIN_FILE=$toolchain", '-DCMAKE_BUILD_TYPE=Release')
        if ($ok -and (Invoke-Step "CMake 编译 examples\$name" $cmake.Path @('--build', $build))) {
            $targets = @()
            if ($name -eq 'hello') { $targets = @('hello-c', 'hello-cxx') }
            elseif ($name -eq 'mbddf') { $targets = @('mbddf-demo') }
            else { $targets = @('app') }
            Test-Binaries "检查 CMake 编译的 examples\$name" ($targets | ForEach-Object { Join-Path $build $_ })
        }
    }
}

Write-Host ''
if ($failures.Count -eq 0) {
    Write-Host '自检通过：编出的程序都能在 RK1（智能实时操作系统 1.0）上运行。' -ForegroundColor Green
    Write-Host "编出的程序在 $out，可以用 tools\deploy.cmd 传到板子上试运行。"
    exit 0
}
Write-Host '自检没有通过：' -ForegroundColor Red
foreach ($f in $failures) { Write-Host "  - $f" }
Write-Host "输出目录：$out"
exit 1
